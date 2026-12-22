// 在临时配置和真正的 Qt Quick 窗口中验证业务入口，生成的预览和密钥均为测试数据。
#include <winsock2.h>
#include "session.hpp"
#include "qt_dialog_checks.hpp"
#include "qt_ui_checks.hpp"
#include "service.hpp"
#include "service_tray.hpp"
#include "qt_tray_checks.hpp"
#include "startup.hpp"
#include "browser_test_registry.hpp"
#include "ui_tools.hpp"
#include "sql_vault.hpp"
#include "remote_vault.hpp"
#include "dav_credentials.hpp"
#include <QApplication>
#include <QProcess>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickWindow>
#include <QQuickItem>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTest>
#include <QSignalSpy>
#include <QStandardPaths>
#if QT_VERSION >= QT_VERSION_CHECK(6, 12, 0)
#include <QAccessibilityHints>
#include <QStyleHints>
#endif
#include <QTemporaryDir>
#include <QFile>
#include <QBuffer>
#include <QPainter>
#include <QDirIterator>
#include <QDialog>
#include <QTimer>
#include <QDesktopServices>
#include <QUrl>

// 验证真实列表点击交给系统的完整网址，测试期间将 HTTPS 接收到内存，避免启动外部浏览器。
class BookmarkOpener final : public QObject {
    Q_OBJECT
  public:
    QUrl opened;
    int count{};
  public Q_SLOTS:
    void capture(const QUrl &url) { opened = url; ++count; }
};

// 文件选择返回临时路径；真实窗口、附件操作及导出写入仍走发布程序的业务代码。
class TestUiTools final : public UiTools {
  public:
    QString chosenDirectory;
    QString chosenFile;
    QString vaultStartDirectory;
    int filePrompts{};
    // 只在测试进程内核对复制内容，也可模拟剪贴板被占用。
    QString copiedText;
    bool allowCopy{true};
    bool copy(const QString &text) override {
        if (!allowCopy || text.isEmpty())
            return false;
        copiedText = text;
        return true;
    }
    QString chooseVault(bool, const QString &, const QString &directory) override {
        vaultStartDirectory = directory;
        ++filePrompts;
        return chosenFile;
    }
    QString chooseFile(bool, const QString &, const QString &, const QString &) override {
        ++filePrompts;
        return chosenFile;
    }
    QString chooseFolder(const QString &) override { return chosenDirectory; }
};

namespace {
using namespace qtCheck;
// 通过系统双击事件打开，不能用两次程序化触发绕开鼠标与拖动的竞争。
void doubleClick(QQuickWindow *window, const QString &name) {
    auto *row = visibleItem(window, name);
    QTest::mouseDClick(window, Qt::LeftButton, {}, row->mapToScene(row->boundingRect().center()).toPoint());
}
// 鼠标进入整行才显示操作，悬停与点击分别经过 Qt 窗口的命中测试。
void hoverRow(QQuickWindow *window, const QString &id) {
    auto *row = visibleItem(window, "bookmarkRow-" + id);
    QTest::mouseMove(window, row->mapToScene(row->boundingRect().center()).toPoint());
    auto *action = visibleItem(window, "removeBookmark-" + id);
    waitFor([&] { return action->opacity() == 1; }, "hover did not reveal delete");
}

// 完整按下、越过拖动阈值、移动、松开，覆盖列表与独立目录树之间的抓取。
void dragRow(QQuickWindow *window, const QString &from, const QString &to, double vertical = 0.5) {
    auto *src = visibleItem(window, from);
    auto *dst = visibleItem(window, to);
    const QPoint start = src->mapToScene(src->boundingRect().center()).toPoint();
    const QPoint end = dst->mapToScene({dst->width() * 0.5, dst->height() * vertical}).toPoint();
    QTest::mousePress(window, Qt::LeftButton, {}, start);
    QTest::mouseMove(window, start + QPoint(14, 0), 10);
    QTest::mouseMove(window, (start + end) / 2, 10);
    QTest::mouseMove(window, end, 10);
    QTest::mouseRelease(window, Qt::LeftButton, {}, end);
}
// 眼睛只改变显示状态；在真实 Qt 顶层窗输入后，最小化还原应保留输入内容。
void exercisePassword(QQuickWindow *window, const QString &name, bool minimize = false) {
    auto *field = visibleItem(window, name);
    field->forceActiveFocus();
    QTest::keyClick(window, Qt::Key_P);
    QTest::keyClick(window, Qt::Key_B);
    require(field->property("text").toString().size() == 2, "keyboard input lost");
    click(window, name + "Eye");
    require(field->property("revealed").toBool() && window->isVisible() &&
                window->visibility() != QWindow::Minimized,
            "eye hid the window");
    click(window, name + "Eye");
    require(!field->property("revealed").toBool(), "eye did not mask password");
    if (minimize) {
        window->showMinimized();
        waitFor([&] { return window->visibility() == QWindow::Minimized; }, "window did not minimize");
        window->showNormal();
        window->requestActivate();
        waitFor([&] { return window->isExposed() && window->visibility() != QWindow::Minimized; },
                "window did not restore");
        require(field->property("text").toString().size() == 2, "restore cleared password");
    }
    field->setProperty("text", "");
}
QQuickWindow *load(QQmlApplicationEngine &engine, const QString &file) {
    const auto program = file == "WebDav.qml" ? Startup::Program::Server : Startup::Program::Client;
    engine.rootContext()->setContextProperty("startup", new Startup(program, false, &engine));
    if (program == Startup::Program::Client)
        engine.rootContext()->setContextProperty("trayAvailable", true);
    engine.load(QUrl("qrc:/qml/" + file));
    require(!engine.rootObjects().isEmpty(), "QML root did not load");
    auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
    waitFor([&] { return window && window->isExposed(); }, "window was not exposed");
    return window;
}

// 开关只在系统设置中展示，工具栏的齿轮在锁定和解锁状态都能从真实坐标点击。
QObject *openSystemSettings(QQuickWindow *window) {
    require(!item(window->contentItem(), "startupToggle") && !item(window->contentItem(), "closeToTrayToggle"),
            "system preferences leaked onto a client page");
    auto *dialog = window->findChild<QObject *>("systemSettings");
    click(window, "openSystemSettings");
    waitFor([&] { return dialog && dialog->property("opened").toBool(); }, "system settings did not open");
    const auto center = [window](const QString &name) {
        auto *control = visibleItem(window, name);
        return control->mapToScene(control->boundingRect().center());
    };
    const auto first = center("startupToggle"), second = center("closeToTrayToggle");
    require(qAbs(first.x() - second.x()) < 1 && first.y() < second.y(), "system settings switches misaligned");
    return dialog;
}
void closeSystemSettings(QQuickWindow *window, QObject *dialog) {
    click(window, "dialogClose");
    waitFor([&] { return !dialog->property("visible").toBool(); }, "system settings did not close");
}

// 所有点击都在当前进程的临时 HKCU 内完成。核对真实命令行，重新读取并检查另一个程序完全独立。
void checkStartupToggle(QQuickWindow *window, Startup::Program program) {
    browser_tests::TestRegistry registry;
    registry.mapCurrentUser();
    auto *toggle = visibleItem(window, "startupToggle");
    const bool server = program == Startup::Program::Server;
    Startup other(server ? Startup::Program::Client : Startup::Program::Server, false);
    Startup same(program, false);
    require(!same.enabled() && !other.enabled(), "unexpected startup entry");
    other.setEnabled(true);
    click(window, "startupToggle");
    require(same.enabled() && other.enabled() && toggle->property("checked").toBool(), "startup toggle not saved");
    wchar_t command[MAX_PATH + 1]{};
    DWORD bytes = sizeof(command);
    const auto result = RegGetValueW(registry.key, L"Software\\Microsoft\\Windows\\CurrentVersion\\Run",
        server ? L"Gsync-Server" : L"Gsync", RRF_RT_REG_SZ, nullptr, command, &bytes);
    require(result == ERROR_SUCCESS && QString::fromWCharArray(command) ==
            "\"" + QDir::toNativeSeparators(QCoreApplication::applicationFilePath()) + "\" --startup",
            "startup must quote this executable and pass only the tray argument");
    click(window, "startupToggle");
    require(!same.enabled() && other.enabled() && !toggle->property("checked").toBool(),
            "turning off startup affected another program");
}
// 在真正的 HWND 上验证拖动、边缘缩放与贴靠热区，再走 Qt 的最大化、全屏、还原入口。
void checkDesktopFrame(QQuickWindow *window) {
    const HWND hwnd = reinterpret_cast<HWND>(window->winId());
    const auto style = GetWindowLongPtrW(hwnd, GWL_STYLE);
    require(!(style & WS_CAPTION) && (style & WS_THICKFRAME), "wrong desktop frame style");
    // 无边框主窗口必须由任务栏识别，并能直接提供大小两种图标。
    const auto extended = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
    require((extended & WS_EX_APPWINDOW) && !(extended & WS_EX_TOOLWINDOW) &&
            SendMessageW(hwnd, WM_GETICON, ICON_BIG, 0) && SendMessageW(hwnd, WM_GETICON, ICON_SMALL, 0),
            "desktop taskbar icon unavailable");
    const auto hit = [&](int x, int y) {
        POINT native{MulDiv(x, GetDpiForWindow(hwnd), 96), MulDiv(y, GetDpiForWindow(hwnd), 96)};
        ClientToScreen(hwnd, &native);
        return SendMessageW(hwnd, WM_NCHITTEST, 0, MAKELPARAM(native.x, native.y));
    };
    require(hit(1, 1) == HTTOPLEFT && hit(window->width()/2, 18) == HTCAPTION &&
            hit(window->width()-69, 16) == HTMAXBUTTON && hit(window->width()/2, 110) == HTCLIENT,
            "caption, maximize or resize hit target missing");
    click(window, "windowMaximize");
    waitFor([&] { return window->visibility() == QWindow::Maximized; }, "maximize command failed");
    MONITORINFO info{sizeof(info)};
    GetMonitorInfoW(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST), &info);
    RECT bounds{};
    GetWindowRect(hwnd, &bounds);
    require(EqualRect(&info.rcWork, &bounds), "maximized window did not fit the work area");
    click(window, "windowMaximize");
    waitFor([&] { return window->visibility() == QWindow::Windowed; }, "restore command failed");
    window->showFullScreen();
    waitFor([&] { return window->visibility()==QWindow::FullScreen; }, "fullscreen failed");
    require(!window->findChild<QQuickItem *>("desktopCaption")->isVisible() && hit(1,1)==HTCLIENT,
            "full screen kept a caption or resize edge");
    window->showNormal();
    waitFor([&] { return window->isExposed() && window->visibility()==QWindow::Windowed; }, "fullscreen restore failed");
}
void capture(QQuickWindow *window, const QString &path) {
    if (path.isEmpty())
        return;
    QTest::qWait(150);
    require(window->grabWindow().save(path), "could not capture rendered window");
}

// 直接测量物理像素，不能用图标画布的尺寸代替可见边界。四边应有实色，圆角仍透出背景。
void checkTrayBounds(const QIcon &icon) {
    for (int side : {16, 20, 24, 32, 40, 48, 64}) {
        const QSize size(side, side);
        const auto image = icon.pixmap(size, 1.0).toImage();
        const int mid = side / 2;
        require(image.size() == size && qAlpha(image.pixel(0, mid)) > 128 && qAlpha(image.pixel(side - 1, mid)) > 128
                && qAlpha(image.pixel(mid, 0)) > 128 && qAlpha(image.pixel(mid, side - 1)) > 128
                && qAlpha(image.pixel(0, 0)) < 64, "tray retained transparent padding or lost its rounded corners");
    }
}

// 光迹从十二点出发，每八分之一圈经过同一半径上的下一个采样点，不沿方形图标拐弯。
void checkTrayOverlay(const DavService &server) {
    const auto first = server.trayIcon(0);
    checkTrayBounds(first);
    const auto start = first.pixmap(QSize(64, 64), 1.0).toImage();
    const QRect center(20, 20, 24, 24);
    for (int step = 0; step < 8; ++step) {
        const auto frame = server.trayIcon(step / 8.0).pixmap(QSize(64, 64), 1.0).toImage();
        const auto point = QLineF::fromPolar(64 * 0.41, 90 - step * 45).p2() + QPointF(32, 32);
        const auto light = frame.pixelColor(int(point.x()), int(point.y()));
        require(light.green() > 240 && light.blue() > 220 && light.green() > light.red() + 25,
                "tray highlight missed its circular path");
        require(frame.copy(center) == start.copy(center), "tray animation moved the lock center");
        for (int y = 0; y < frame.height(); ++y)
            for (int x = 0; x < frame.width(); ++x)
                require(qAlpha(frame.pixel(x, y)) == qAlpha(start.pixel(x, y)),
                        "tray highlight changed the icon outline");
    }
}

// 从实际渲染结果确认光迹可见且中心留空。窗口和托盘分别检查隐藏、恢复与循环。
void checkServiceRotation(QQuickWindow *window, DavService &server, ServiceTray &tray, QQuickItem *trail) {
    auto *badge = visibleItem(window, "serviceBadge");
    const auto activeIcon = window->icon().pixmap(32).toImage();
    const auto rotating = [badge] { return badge->property("animate").toBool(); };
    const auto image = window->grabWindow();
    const auto scale = qreal(image.width()) / window->width();
    // 用固定图标位取样，避免旋转后包围盒的四角伸到相邻文字区域。
    const auto *slot = trail->parentItem();
    const auto origin = (slot->mapToScene({}) * scale).toPoint();
    const auto area = image.copy(QRect(origin, (slot->size() * scale).toSize()));
    const auto background = area.pixel(0, 0);
    int visiblePixels = 0;
    for (int y = 0; y < area.height(); ++y)
        for (int x = 0; x < area.width(); ++x)
            if (area.pixel(x, y) != background)
                ++visiblePixels;
    require(visiblePixels > 8 && area.pixel(area.rect().center()) == background,
            "service trail missing or center filled");
#if QT_VERSION >= QT_VERSION_CHECK(6, 12, 0)
    if (QGuiApplication::styleHints()->accessibility()->motionPreference() == Qt::MotionPreference::ReducedMotion) {
        QTest::qWait(200);
        require(!rotating() && trail->rotation() == 0
                && tray.icon().pixmap(32).toImage() == server.trayIcon().pixmap(32).toImage(),
                "service animation ignored reduced motion");
        return;
    }
#endif
    waitFor([&] { return trail->rotation() > 310; }, "service highlight did not advance");
    waitFor([&] { return trail->rotation() < 50; }, "service rotation did not loop");
    waitFor([&] { return trail->rotation() > 90; }, "service rotation stopped after one turn");
    window->showMinimized();
    waitFor([&] { return !rotating(); }, "animation continued while minimized");
    const auto paused = trail->rotation();
    QTest::qWait(120);
    require(trail->rotation() == paused && server.running(), "minimized animation kept ticking or service stopped");
    window->showNormal();
    waitFor([&] { return rotating() && trail->rotation() != paused; }, "animation did not resume");
    window->hide();
    require(!rotating() && server.running(), "hidden service kept animating or stopped listening");

    // 主窗隐藏后，高光仍须完整循环，任务栏不参与动画。
    checkTrayOverlay(server);
    const auto first = server.trayIcon(0).pixmap(16).toImage();
    const auto next = server.trayIcon(0.25).pixmap(16).toImage();
    const auto trayFrame = [&] { return tray.icon().pixmap(16).toImage(); };
    waitFor([&] { return trayFrame() == first; }, "tray did not rotate when hidden");
    waitFor([&] { return trayFrame() == next; }, "tray highlight did not move around lock");
    waitFor([&] { return trayFrame() == first; }, "tray rotation did not loop");
    require(window->icon().pixmap(32).toImage() == activeIcon, "tray animation changed the window icon");
    window->showNormal();
    waitFor([&] { return window->isExposed() && rotating() && trail->rotation() > 0; },
            "hidden animation did not resume");
}

// 两列在最小窗口也不能互相覆盖。切换远端和开启本地同步是不同的入口，备份区不再提供远端恢复。
void checkConnections(QQuickWindow *window, const QString &location, bool remote) {
    checkFormRow(window, {"nav2"});
    require(!item(window->contentItem(), "configureAI"), "sync page retained the assistant settings");
    // 切换本地库或远程库后，侧栏和当前页面仍使用同一个功能名称。
    const auto title = QStringLiteral("同步");
    require(visibleItem(window, "nav2Label")->property("text") == title
            && visibleItem(window, "syncHeading")->property("text") == title, "sync navigation title mismatch");
    const auto bounds = [&](const QString &name) {
        auto *control = visibleItem(window, name);
        return control->mapRectToScene(QRectF(QPointF{}, control->size()));
    };
    const auto surface = bounds("workspaceSurface");
    auto *path = visibleItem(window, "syncLocation");
    require(path->property("text") == (remote ? location : QDir::toNativeSeparators(location))
            && path->property("selectByMouse").toBool()
            && visibleItem(window, "syncVaultName")->property("text")
                == (remote ? QStringLiteral("远程保险库") : QFileInfo(location).completeBaseName()),
            "connection page lost the vault name or selectable path");
    require(bounds("syncLocation").right() < bounds("connectWebDav").left()
            && surface.contains(bounds("connectWebDav"))
            && qAbs(bounds("syncHeading").center().y() - bounds("nav0").center().y()) <= 1,
            "connection header or path overlapped an action");
    const auto backup = bounds("backupVault");
    require(!item(window->contentItem(), "restoreRemoteVault")
            && visibleItem(window, "connectWebDav")->property("text") ==
                (remote ? QStringLiteral("切换服务器") : QStringLiteral("开启同步"))
            && surface.contains(backup) && surface.contains(bounds("recoveryVault"))
            && bounds("restoreFileVault").top() >= backup.bottom(), "wrong restore actions for vault type");
    for (int index = 0; index < 3; ++index) {
        const auto n = QString::number(index);
        const auto button = bounds("connectBrowser" + n);
        const auto state = bounds("browserStatus" + n);
        require(surface.contains(button) && button.height() == 42 && button.right() < backup.left()
                && state.right() < button.left() && !visibleItem(window, "browserStatus" + n)->property("truncated").toBool(),
                "browser status or connect button clipped");
    }
}

// 两页的搜索框下方应直接接列表，切换时搜索、回收站与右侧空提示不能改变位置。
void checkEmptyLibraries(QQuickWindow *window, const QString &previews) {
    const auto original = window->size();
    auto *surface = visibleItem(window, "workspaceSurface");
    const auto bounds = [&](const QString &name) {
        auto *control = visibleItem(window, name);
        return control->mapRectToScene(QRectF(QPointF{}, control->size()));
    };
    for (const auto size : {original, window->minimumSize()}) {
        window->resize(size);
        QRectF previousSearch, previousTrash, previousPane;
        for (const bool passwords : {false, true}) {
            click(window, passwords ? "nav1" : "nav0");
            const QString searchName = passwords ? "loginSearch" : "bookmarkSearch";
            checkFormRow(window, {searchName});
            const auto search = bounds(searchName);
            const auto list = bounds(passwords ? "loginList" : "folderList");
            const auto trash = bounds(passwords ? "passwordTrash" : "bookmarkTrash");
            const auto pane = bounds("libraryPane");
            const auto empty = bounds("libraryEmpty");
            const auto title = bounds("libraryTitle");
            const auto command = bounds(passwords ? "addEntry" : "openWebTools");
            require(!visibleItem(window, "helloSettingsLabel")->property("truncated").toBool()
                    && qAbs(bounds("nav0").center().y() - title.center().y()) <= 1
                    && qAbs(bounds("helloSettings").center().y() - trash.center().y()) <= 1,
                    "sidebar label clipped or navigation rows misaligned");
            require(surface == visibleItem(window, "workspaceSurface") && window->size() == size
                    && bounds("workspaceSurface").contains(pane) && pane.right() <= size.width()
                    && trash.bottom() <= size.height() && command.left() >= title.right()
                    && command.right() <= search.right() && !visibleItem(window, "libraryTitle")->property("truncated").toBool(),
                    "workspace clipped a title or command");
            require(list.top() > search.bottom() && list.top() - search.bottom() <= 16
                    && list.bottom() <= trash.top() && list.height() > 100
                    && QLineF(empty.center(), pane.center()).length() <= 1,
                    "extra heading space above list or misplaced empty state");
            if (passwords)
                require(previousSearch == search && previousTrash == trash && previousPane == pane,
                        "library navigation jumped between pages");
            previousSearch = search;
            previousTrash = trash;
            previousPane = pane;
            if (!previews.isEmpty())
                capture(window, previews + (passwords ? "/passwords-empty" : "/bookmarks-empty")
                                + (size == original ? ".png" : "-small.png"));
        }
    }
    window->resize(original);
}

// 最小窗口也必须保留完整图标、表单和生成工具，失败提示不能把按钮或字段挤走。
void checkLandingForm(QQuickWindow *window, const QString &previews, const QString &route) {
    if (route == "unlock")
        checkFormRow(window, {"unlockPassword", "unlockSubmit"});
    else
        checkFormRow(window, {"formHome", "formSubmit"});
    auto *icon = visibleItem(window, "vaultFormIcon");
    auto *panel = visibleItem(window, "vaultPanel");
    auto *tool = visibleItem(window, "homeGenerator");
    const auto card = panel->mapRectToScene(panel->boundingRect());
    const auto heading = icon->mapRectToScene(icon->boundingRect());
    const auto generator = tool->mapRectToScene(tool->boundingRect());
    require(icon->property("status").toInt() == 1 && heading.top() >= window->property("captionHeight").toInt()
            && heading.bottom() < card.top() && generator.top() > card.bottom() && generator.bottom() <= window->height()
            && qAbs(heading.center().x() - card.center().x()) <= 1, "landing form clipped or missing artwork");
    if (route != "unlock") {
        checkActionIcon(window, "formHome", 0xE80F);
        const auto before = visibleItem(window, "formSubmit")->mapToScene({});
        click(window, "formSubmit");
        auto *error = visibleItem(window, "formFeedback");
        QTest::qWait(40);
        require(!error->property("text").toString().isEmpty() && window->property("route") == route
                && panel->mapRectToScene(panel->boundingRect()) == card
                && visibleItem(window, "formSubmit")->mapToScene({}) == before, "validation moved the form");
    }
    if (!previews.isEmpty()) capture(window, previews + "/" + route + "-small.png");
}

// 在操作完成事件返回窗口之前抓取首帧。比较表单的实际像素，避免禁用色或空白按钮一闪而过。
void submitLanding(QQuickWindow *window, const QString &buttonName, const QStringList &controls,
                   const QString &previews) {
    auto *button = visibleItem(window, buttonName);
    const auto route = window->property("route").toString();
    // 回环服务端也有独立窗口。先让客户端回到前台，避免把切换活动窗口的绘制差异算作提交变化。
    window->requestActivate();
    waitFor([&] { return window->isActive(); }, "landing form did not become active");
    window->contentItem()->forceActiveFocus();
    QTest::mouseMove(window, QPoint(10, 80));
    checkFormRow(window, {buttonName});
    const auto before = window->grabWindow();
    const auto bounds = [&](QQuickItem *control) {
        const auto area = control->mapRectToScene(QRectF(QPointF{}, control->size()));
        return QRectF(area.topLeft() * before.devicePixelRatio(), area.size() * before.devicePixelRatio()).toAlignedRect();
    };
    const auto buttonArea = bounds(button);
    click(window, buttonName);
    auto *spinner = item(button, "submitSpinner");
    require(!button->isEnabled() && button->property("text").toString().isEmpty() && spinner
            && spinner->size() == QSizeF(18, 18)
            && spinner->property("status").toInt() == 1 && bounds(button) == buttonArea
            && (bounds(spinner).center() - buttonArea.center()).manhattanLength() <= 2,
            "loading button changed size or did not show the centered spinner");
    const auto busy = window->grabWindow();
    if (!previews.isEmpty()) {
        require(before.save(previews + "/" + route + "-ready.png"), "could not capture ready state");
        require(busy.save(previews + "/" + route + "-loading.png"), "could not capture loading state");
    }
    const auto sample = buttonArea.topLeft() + QPoint(buttonArea.width() / 8, buttonArea.height() / 2);
    require(before.pixelColor(sample) == busy.pixelColor(sample), "submit button changed color while loading");
    for (const auto &name : controls) {
        auto *control = item(window->contentItem(), name);
        require(control && !control->isEnabled(), qPrintable(name + " still interactive while loading"));
        const auto area = bounds(control);
        require(before.copy(area) == busy.copy(area), qPrintable(name + " changed color while loading"));
    }
}

// 解锁和新建只有一个选择入口，名称与路径都不能覆盖右侧操作，整行可以用键盘触发。
void checkVaultLocation(QQuickWindow *window, bool creating) {
    auto *row = visibleItem(window, "vaultLocation");
    auto *button = visibleItem(window, creating ? "browseVault" : "changeVault");
    auto *action = visibleItem(window, "locationAction");
    auto *path = visibleItem(window, creating ? "createPath" : "unlockPath");
    const auto right = action->mapRectToItem(row, action->boundingRect());
    require(button->size() == row->size() && button->isEnabled() && button->activeFocusOnTab()
            && right.right() <= row->width() - 12 && right.width() > 30
            && path->mapToItem(row, QPointF(path->width(), 0)).x() + 8 <= right.left()
            && qAbs(right.center().y() - row->height() / 2) <= 1, "vault location control clipped or inaccessible");
}

// 静态展示按目录缩短，选中后仍能获取原始完整路径。远端地址不能换成文件分隔符。
void checkLocationField(QQuickWindow *window) {
    auto *path = visibleItem(window, "createPath");
    const auto longName = QString(100, 'a');
    for (const auto &pair : {qMakePair(QStringLiteral("C:/用户/"), QStringLiteral("C:\\用户\\")),
                             qMakePair(QStringLiteral("//server/docs/"), QStringLiteral("\\\\server\\docs\\")),
                             qMakePair(QStringLiteral("https://example.test/"), QStringLiteral("https://example.test/"))}) {
        const bool local = !pair.first.startsWith("https:");
        const auto original = pair.first + longName + "/工作/资料.gsync";
        const auto complete = local ? QDir::toNativeSeparators(original) : original;
        window->setProperty("file", original);
        auto *caption = item(path, "pathCaption");
        const auto expected = pair.second + (local ? QStringLiteral("…\\工作\\资料.gsync") : QStringLiteral("…/工作/资料.gsync"));
        require(caption && caption->property("text") == expected && path->property("text") == complete,
                "location lost its root, final folder or original value");
        click(window, "createPath");
        require(path->hasActiveFocus(), "read-only path did not receive mouse focus");
        QTest::keyClick(window, Qt::Key_A, Qt::ControlModifier);
        require(path->property("selectedText") == complete, "selection returned an abbreviated path");
        click(window, "createPassword");
    }
}

// 临时授权由独立进程生成。这里只检查正式界面发现授权、切库和密码解锁，不调用真人 PIN 窗口。
void checkHelloRestart(const QString &profile, const QString &other, const QString &previews) {
    QProcess fixture;
    fixture.setProcessChannelMode(QProcess::ForwardedChannels);
    fixture.start(QCoreApplication::applicationDirPath() + "/HelloBindingCheck.exe", {"--fixture", profile});
    require(fixture.waitForFinished(45000) && fixture.exitStatus() == QProcess::NormalExit && fixture.exitCode() == 0,
            "Hello binding checks failed");
    Session session(profile.toStdWString());
    TestUiTools tools;
    QQmlApplicationEngine client;
    client.rootContext()->setContextProperty("vault", &session);
    client.rootContext()->setContextProperty("systemUi", &tools);
    auto *window = load(client, "Client.qml");
    tools.owner = window;
    checkFormRow(window, {"unlockPassword", "unlockSubmit", "helloUnlock"});
    require(!session.opened() && session.hello(), "restart did not offer Hello or unlocked automatically");
    if (!previews.isEmpty()) capture(window, previews + "/hello-restart.png");
    tools.chosenFile = other;
    click(window, "changeVault");
    require(!session.hello() && !item(window->contentItem(), "helloUnlock") && session.location() != other,
            "file selection reused another vault's authorization");
    tools.chosenFile = session.location();
    click(window, "changeVault");
    visibleItem(window, "helloUnlock");
    session.openLocal(session.location(), "restart-fixture", false);
    require(visibleItem(window, "helloSettings")->property("switchedOn").toBool(),
            "password unlock forgot the saved authorization");
    auto *dialog = openSystemSettings(window);
    // 工作区开启，关闭后必须锁库；恢复到解锁页后仍能独立关闭该选项。
    browser_tests::TestRegistry registry;
    registry.mapCurrentUser();
    Startup clientSettings(Startup::Program::Client, false);
    require(!clientSettings.closeToTray(), "close to tray should be opt-in");
    click(window, "closeToTrayToggle");
    require(clientSettings.closeToTray() && !clientSettings.enabled(), "tray setting changed startup");
    if (!previews.isEmpty()) capture(window, previews + "/system-settings.png");
    closeSystemSettings(window, dialog);
    click(window, "windowClose");
    waitFor([&] { return !window->isVisible() && !session.opened(); }, "client stayed unlocked in tray");
    window->show();
    waitFor([&] { return window->isExposed(); }, "client could not return from tray");
    visibleItem(window, "helloUnlock");
    dialog = openSystemSettings(window);
    require(visibleItem(window, "closeToTrayToggle")->property("checked").toBool(), "tray setting lost on lock");
    click(window, "closeToTrayToggle");
    require(!clientSettings.closeToTray(), "client could not turn off close to tray");
    closeSystemSettings(window, dialog);
}

// 无最近记录时，三个入口等宽且可独立使用。生成器关闭和文件选择取消均应回到原页面。
void checkStartPage(const pb::Path &root, const QString &file, const QString &previews) {
    Session session(root);
    TestUiTools tools;
    QQmlApplicationEngine client;
    client.rootContext()->setContextProperty("vault", &session);
    client.rootContext()->setContextProperty("systemUi", &tools);
    auto *window = load(client, "Client.qml");
    tools.owner = window;
    auto *settings = openSystemSettings(window);
    checkStartupToggle(window, Startup::Program::Client);
    closeSystemSettings(window, settings);
    qtCheck::exerciseFilePickers(window, previews);
    auto *open = visibleItem(window, "startOpen");
    auto *create = visibleItem(window, "startCreate");
    auto *connect = visibleItem(window, "startConnect");
    // 主页直接打开远程库，已解锁本地库才提供双向同步入口。
    require(connect->property("text") == QStringLiteral("连接服务器"), "wrong remote vault entry on home page");
    auto *generate = visibleItem(window, "homeGenerator");
    auto checkLayout = [&] {
        // 主页中央和标题栏同时显示品牌，标题栏标记不能误由居中图标代替。
        auto *caption = visibleItem(window, "desktopCaption");
        auto *mark = item(caption, "gsyncBrandMark");
        auto *title = item(caption, "captionTitle");
        require(mark && mark->property("source").toUrl() == QUrl("qrc:/Gsync.ico")
                && title && title->property("text") == "Gsync", "home caption brand missing");
        const auto row = open->mapRectToScene(open->boundingRect());
        for (auto *action : {open, create, connect}) {
            auto *icon = item(action, "vaultActionIcon");
            auto *labels = item(action, "vaultActionLabels");
            const auto bounds = action->mapRectToScene(action->boundingRect());
            require(qAbs(bounds.width() - row.width()) <= 1 && bounds.top() == row.top()
                    && icon && labels && icon->property("status").toInt() == 1, "start card layout or artwork missing");
            const auto artwork = icon->mapRectToScene(icon->boundingRect());
            const auto copy = labels->mapRectToScene(labels->boundingRect());
            require(artwork.top() >= bounds.top() + 16 && artwork.bottom() + 12 <= copy.top()
                    && copy.bottom() <= bounds.bottom() - 16, "start card lost inner spacing");
        }
        const auto tool = generate->mapRectToScene(generate->boundingRect());
        require(tool.top() > row.bottom() && tool.bottom() < window->height() &&
                qAbs(tool.center().x() - window->width() / 2) <= 1, "generator misplaced");
    };
    checkLayout();
    if (!previews.isEmpty()) capture(window, previews + "/start.png");
    window->resize(window->minimumSize());
    waitFor([&] {
        const auto left = open->mapRectToScene(open->boundingRect()).left();
        const auto right = connect->mapRectToScene(connect->boundingRect()).right();
        return window->size() == window->minimumSize() && left > 0 && qAbs(left + right - window->width()) <= 1;
    }, "start cards did not reflow at minimum size");
    QTest::mouseMove(window, create->mapToScene(create->boundingRect().center()).toPoint());
    waitFor([&] { return create->property("hovered").toBool(); }, "start card hover missed");
    checkLayout();
    if (!previews.isEmpty()) capture(window, previews + "/start-small.png");
    click(window, "homeGenerator");
    visibleItem(window, "generatorPreview");
    QTest::keyClick(window, Qt::Key_Escape);
    waitFor([&] { return !item(window->contentItem(), "generatorPreview"); }, "generator did not dismiss");
    click(window, "startOpen");
    require(tools.filePrompts == 1 && window->property("route") == "start", "cancel left start page");
    const auto documents = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
    const auto initialDirectory = !documents.isEmpty() && QDir(documents).exists() ? documents : QDir::homePath();
    require(tools.vaultStartDirectory == initialDirectory &&
            session.vaultPickerDirectory("relative.gsync") == initialDirectory &&
            session.vaultPickerDirectory("https://example.test/dav/sample.gsync") == initialDirectory &&
            session.vaultPickerDirectory(file + "/missing/new.gsync") == initialDirectory,
            "empty, relative, remote or unavailable location selected an invalid initial folder");
    click(window, "startCreate");
    checkFormRow(window, {"createPassword", "createConfirm"});
    checkVaultLocation(window, true);
    checkLandingForm(window, previews, "create");
    click(window, "createPath");
    require(tools.filePrompts == 2 && window->property("file").toString().isEmpty()
            && tools.vaultStartDirectory == initialDirectory, "cancelled save chose a path");
    tools.chosenFile = file;
    click(window, "locationAction");
    require(tools.filePrompts == 3 && window->property("file").toString() == file
            && visibleItem(window, "vaultName")->property("text") == QFileInfo(file).completeBaseName()
            && visibleItem(window, "createPassword")->hasActiveFocus(), "selecting a save location lost the name or focus");
    checkLocationField(window);
    require(tools.filePrompts == 3, "selecting location text opened a file picker");
    click(window, "formHome");
    click(window, "startConnect");
    checkFormRow(window, {"davUser", "davPassword"});
    checkLandingForm(window, previews, "connect");
    click(window, "formHome");
    tools.chosenFile = file;
    click(window, "startOpen");
    checkLandingForm(window, previews, "unlock");
    checkVaultLocation(window, false);
    tools.chosenFile.clear();
    visibleItem(window, "unlockPassword")->setProperty("text", "pending");
    visibleItem(window, "changeVault")->forceActiveFocus();
    QTest::keyClick(window, Qt::Key_Space);
    require(tools.filePrompts == 5 && visibleItem(window, "unlockPassword")->property("text") == "pending",
            "cancelling vault selection lost the credential or opened twice");
    require(window->property("file").toString() == file && tools.vaultStartDirectory == QFileInfo(file).absolutePath()
            && Session(root).location().isEmpty(), "changing a selection lost its directory or persisted an unopened file");
    require(visibleItem(window, "vaultName")->property("text") == QFileInfo(file).completeBaseName()
            && visibleItem(window, "unlockPath")->property("text") == QDir::toNativeSeparators(file),
            "vault title or full path misformatted");
}
// 检查按钮中央实际画出的轮廓，避免资源存在、按钮可点，主题却把图标缩小或隐藏。
void checkToolbarArtwork(QQuickWindow *window, const QString &name) {
    auto *button = visibleItem(window, name);
    const auto center = button->mapToScene(button->boundingRect().center());
    waitFor([&] {
        const auto frame = window->grabWindow();
        const auto scale = frame.devicePixelRatio();
        const QRect area(qRound((center.x() - 10) * scale), qRound((center.y() - 10) * scale),
                         qRound(20 * scale), qRound(20 * scale));
        const auto background = frame.pixelColor(area.topLeft()).lightness();
        QRect ink;
        for (int y = area.top(); y <= area.bottom(); ++y)
            for (int x = area.left(); x <= area.right(); ++x)
                if (qAbs(frame.pixelColor(x, y).lightness() - background) > 50)
                    ink |= QRect(x, y, 1, 1);
        return ink.width() >= 12 * scale && ink.height() >= 12 * scale;
    }, qPrintable(name + " icon did not render at toolbar size"));
}
// 密码编辑须保留详情面板和字段位置；多行备注对齐首行，取消或保存冲突不能覆盖库中记录。
void exerciseInlineLogin(QQuickWindow *window, Session &vault, const QString &id, const QString &directory) {
    auto control = [&](const QString &name) { return visibleItem(window, name); };
    auto *pane = control("loginDetail");
    auto *caption = control("loginCaption-notes");
    const auto origin = caption->mapToScene({});
    auto firstLine = [](QQuickItem *item) { return item->mapToScene({0, item->baselineOffset()}).y(); };
    require(qAbs(firstLine(caption) - firstLine(control("loginValue-notes"))) <= 1,
            "notes caption not aligned to first line");
    require(!item(pane, "copyLogin-notes") && item(pane, "copyLogin-url") && item(pane, "copyLogin-username")
                && item(pane, "copyLogin-password"), "incorrect field copy actions");
    const auto original = vault.detail(false, id);
    click(window, "editLogin");
    auto *title = control("entryTitle");
    waitFor([&] { return title->hasActiveFocus(); }, "title editor did not receive focus");
    checkActionIcon(window, "entrySave", 0xE74E);
    checkActionIcon(window, "entryCancel", 0xE711);
    checkFormRow(window, {"entryTitle", "entryCancel", "entrySave"});
    require(control("loginDetail") == pane && control("loginCaption-notes") == caption
                && caption->mapToScene({}) == origin, "editing moved detail rows");
    auto *note = control("entry-notes");
    note->setProperty("cursorPosition", 0);
    if (!directory.isEmpty())
        capture(window, directory + "/password-edit-inline.png");
    // 用首字符光标矩形核对多行输入的实际排版。
    waitFor([&] {
        auto top = note->mapToScene(note->property("cursorRectangle").toRectF().topLeft()).y();
        return qAbs(top - caption->mapToScene({0, caption->property("topPadding").toReal()}).y()) <= 2;
    }, "editable notes not aligned to first line");
    control("entry-notes")->setProperty("text", "discard this draft");
    control("entryCancel")->forceActiveFocus();
    QTest::keyClick(window, Qt::Key_Space);
    require(vault.detail(false, id) == original && !item(pane, "entryPassword"), "cancel changed saved login");

    click(window, "editLogin");
    control("entryTitle")->setProperty("text", "本地草稿");
    auto remote = original;
    remote["notes"] = "同步更新";
    require(vault.save(remote), "concurrent login save failed");
    click(window, "entrySave");
    require(!vault.error().isEmpty() && control("entryTitle")->property("text") == "本地草稿"
                && vault.detail(false, id)["notes"] == remote["notes"], "edit overwrote a newer login");
    click(window, "entryCancel");

    click(window, "editLogin");
    control("entryTitle")->setProperty("text", "团队账号");
    control("entry-url")->setProperty("text", "");
    control("entry-username")->setProperty("text", "editor");
    control("entryPassword")->setProperty("text", "updated-secret");
    control("entry-notes")->setProperty("text", "第一行\n第二行");
    click(window, "entrySave");
    auto updated = vault.detail(false, id);
    require(updated["title"] == "团队账号" && updated["url"].toString().isEmpty() && updated["username"] == "editor"
                && updated["notes"] == "第一行\n第二行" && updated["password"] == "updated-secret"
                && updated["revision"] != original["revision"], "inline field changes were not saved");
    require(!item(pane, "entryPassword") && !item(pane, "copyLogin-url")
                && control("loginValue-password")->property("text").toString() == QStringLiteral("••••••••"),
            "read mode retained a password editor or exposed an empty action");
}
// 卡片悬停、弹窗取消和确认分别验证；草稿操作只在保存时落库，不能按重名文件误删。
void exerciseLoginAttachments(QQuickWindow *window, Session &vault, TestUiTools &ui, const QString &id,
                             const QString &directory, const QString &previews) {
    auto control = [&](const QString &name) { return visibleItem(window, name); };
    auto files = [&] { return vault.detail(false, id)["attachments"].toList(); };
    auto idle = [&] { waitFor([&] { return !vault.busy(); }, "attachment operation did not finish"); };
    auto write = [](const QString &path, const QByteArray &data) {
        QFile file(path);
        require(file.open(QIODevice::WriteOnly) && file.write(data) == data.size(), "attachment fixture failed");
    };
    auto *section = control("loginAttachments");
    auto *notes = control("loginValue-notes");
    auto hover = [&](const QString &name) {
        auto *tile = control(name);
        QTest::mouseMove(window, tile->mapToScene(tile->boundingRect().center()).toPoint());
    };
    auto requestDelete = [&](const QString &tileName, int index) {
        hover(tileName);
        auto *remove = control("removeAttachment-" + QString::number(index));
        // 只显示删除操作的草稿也要保留足够的点击范围。
        require(remove->property("glyph") == QString(QChar(0xE711)) && remove->property("glyphSize").toInt() == 12
                && remove->width() >= 28 && remove->height() >= 28, "incorrect remove glyph or hit area");
        click(window, "removeAttachment-" + QString::number(index));
        checkRemovalDialog(window, "removeAttachmentDialog", "confirmRemoveAttachment");
    };
    auto confirmDelete = [&] {
        click(window, "confirmRemoveAttachment");
        waitFor([&] { return !item(window->contentItem(), "confirmRemoveAttachment"); }, "confirmation did not close");
    };
    require(section->mapToScene({}).y() >= notes->mapToScene({0, notes->height()}).y()
                && control("attachmentName-0")->property("text") == "login.txt", "missing inline attachment list");
    waitFor([&] { return !control("attachmentTile-0")->property("artwork").toString().isEmpty(); },
            "Windows file type icon missing");
    ui.chosenFile.clear();
    click(window, "addLoginAttachment");
    require(files().size() == 1, "cancelled picker modified login");
    const auto first = directory + "/first.txt";
    write(first, "one");
    ui.chosenFile = first;
    click(window, "addLoginAttachment");
    idle();
    auto list = files();
    require(list.size() == 2 && list[1].toMap()["name"] == "first.txt", "direct add failed");
    auto *tile = control("attachmentTile-1");
    auto *add = control("addLoginAttachment");
    waitFor([&] { return tile->width() == tile->height() && tile->size() == add->size()
                && tile->mapToScene({}).x() < add->mapToScene({}).x(); }, "add tile did not follow file tiles");
    // 用旧修订删除必须失败，即使目标身份仍存在也不能误删已更新的文件。
    vault.saveAttachments(id, "old-revision", {QVariantMap{{"id", list[1].toMap()["id"]}, {"source", ""}}}, {});
    idle();
    require(!vault.error().isEmpty() && files() == list, "stale attachment operation changed the list");
    auto leaveTile = [&] {
        hover("loginValue-notes");
        require(!item(section, "downloadAttachment-1") && !item(section, "removeAttachment-1"),
                "idle attachment retained actions");
    };
    leaveTile();
    auto *savedTile = control("attachmentTile-1");
    auto *name = control("attachmentName-1");
    // Label 的 boundingRect 只反映实际文字，预留给长文件名的宽度按布局尺寸核对。
    auto bounds = [savedTile](QQuickItem *part) {
        return part->mapRectToItem(savedTile, QRectF(QPointF{}, part->size()));
    };
    const auto nameBounds = bounds(name);
    // 即使鼠标在卡片外，键盘仍能依次进入下载、删除，并在离开后收起操作。
    savedTile->forceActiveFocus(Qt::TabFocusReason);
    QTest::keyClick(window, Qt::Key_Tab);
    require(control("downloadAttachment-1")->hasActiveFocus(), "Tab skipped attachment download");
    QTest::keyClick(window, Qt::Key_Tab);
    require(control("removeAttachment-1")->hasActiveFocus(), "Tab skipped attachment removal");
    QTest::keyClick(window, Qt::Key_Tab);
    leaveTile();
    ui.chosenFile = directory + "/export.txt";
    const int beforeClick = ui.filePrompts;
    click(window, "attachmentTile-1");
    require(ui.filePrompts == beforeClick && files() == list, "clicking the tile opened a file dialog");
    // 悬停只叠加右上方两个等大的按钮，图标之间移动不能收起操作或改变文件名布局。
    hover("attachmentTile-1");
    auto *download = control("downloadAttachment-1");
    auto *remove = control("removeAttachment-1");
    waitFor([&] { return bounds(download).right() <= bounds(remove).left(); }, "attachment actions overlapped");
    const auto downloadBounds = bounds(download);
    const auto removeBounds = bounds(remove);
    require(download->property("glyph") == QString(QChar(0xE896))
            && download->property("glyphSize") == remove->property("glyphSize"), "attachment icon size mismatch");
    require(downloadBounds.size() == removeBounds.size() && downloadBounds.top() == removeBounds.top()
            && downloadBounds.top() >= 0 && downloadBounds.bottom() <= savedTile->height() / 3
            && removeBounds.right() <= savedTile->width() && removeBounds.right() >= savedTile->width() - 6,
            "attachment controls are not aligned at the top right");
    require(nameBounds.width() >= savedTile->width() - 16 && nameBounds == bounds(name),
            "attachment controls crowded the filename");
    hover("removeAttachment-1");
    hover("downloadAttachment-1");
    require(remove->isVisible() && download->isVisible(), "moving between attachment actions hid controls");
    click(window, "downloadAttachment-1");
    idle();
    leaveTile();
    QFile exported(ui.chosenFile);
    require(exported.open(QIODevice::ReadOnly) && exported.readAll() == "one", "download did not match selected file");
    requestDelete("attachmentTile-1", 1);
    require(control("confirmationTarget")->property("text") == "first.txt" && files().size() == 2
            && control("confirmationEffect")->property("text").toString().contains(QStringLiteral("无法从回收站恢复")),
            "attachment was deleted before confirming its name");
    if (!previews.isEmpty()) capture(window, previews + "/attachment-confirm.png");
    QTest::keyClick(window, Qt::Key_Escape);
    waitFor([&] { return !item(window->contentItem(), "confirmRemoveAttachment"); }, "confirmation stayed open");
    const auto afterCancel = files();
    require(afterCancel.size() == 2, qPrintable(QString("cancel changed attachment count to %1: %2").arg(afterCancel.size()).arg(vault.error())));
    requestDelete("attachmentTile-1", 1);
    confirmDelete();
    idle();
    require(files().size() == 1 && files().first() == list.first(), "delete affected the wrong attachment");

    click(window, "editLogin");
    requestDelete("attachmentTile-0", 0);
    require(control("confirmationEffect")->property("text").toString().contains(QStringLiteral("保存条目")),
            "draft removal did not explain deferred deletion");
    confirmDelete();
    waitFor([&] { return !item(section, "attachmentName-0"); }, "confirmed removal did not update the draft");
    require(files().size() == 1, "draft removed persisted attachment");
    auto *caption = control("attachmentAddCaption");
    require(caption->property("text") == QStringLiteral("添加附件")
            && caption->mapToItem(add, caption->boundingRect().center()).y() > add->height() / 2,
            "empty add tile needs a visible caption under its icon");
    if (!previews.isEmpty()) capture(window, previews + "/attachments-empty.png");
    click(window, "entryCancel");
    require(control("attachmentName-0")->property("text") == "login.txt", "cancel lost original attachment");
    click(window, "editLogin");
    ui.chosenFile = first;
    click(window, "addLoginAttachment");
    control("entry-username")->setProperty("text", "saved-with-attachment");
    click(window, "entrySave");
    idle();
    require(files().size() == 2 && files().first() == list.first()
                && files().last().toMap()["name"] == "first.txt"
                && vault.detail(false, id)["username"] == "saved-with-attachment", "combined save lost fields or file");

    click(window, "addEntry");
    control("entryTitle")->setProperty("text", "带附件的新条目");
    ui.chosenFile = directory + "/unavailable.txt";
    click(window, "addLoginAttachment");
    // 新附件尚在草稿中，点击预览不重选文件，也不提供库内下载。
    auto *draftTile = control("attachmentTile-0");
    auto *addTile = control("addLoginAttachment");
    // Flow 在下一帧把加号移到新卡片后面，再按用户看到的实际位置点击。
    waitFor([&] { return draftTile->mapToScene({}).x() + draftTile->width() <= addTile->mapToScene({}).x(); },
            "staged attachment did not precede add tile");
    const int draftPrompts = ui.filePrompts;
    click(window, "attachmentTile-0");
    require(ui.filePrompts == draftPrompts, "draft tile opened a file picker");
    hover("attachmentTile-0");
    control("removeAttachment-0");
    require(!item(section, "downloadAttachment-0"), "unsaved attachment showed a download action");
    click(window, "addLoginAttachment");
    requestDelete("attachmentTile-1", 1);
    require(control("confirmationEffect")->property("text").toString().contains(QStringLiteral("原文件")),
            "pending attachment was presented as a permanent deletion");
    click(window, "dialogClose");
    waitFor([&] { return !item(window->contentItem(), "confirmRemoveAttachment"); }, "dismissed dialog stayed open");
    require(control("attachmentName-1")->property("text") == "unavailable.txt", "close discarded a staged file");
    requestDelete("attachmentTile-1", 1);
    confirmDelete();
    require(!item(section, "attachmentName-1") && control("attachmentName-0")->property("text") == "unavailable.txt",
            "removing a duplicate draft affected another file");
    click(window, "entrySave");
    idle();
    require(!vault.error().isEmpty() && item(section, "attachmentName-0") && item(window->contentItem(), "entryTitle")
                && vault.entries(false, false, "", "带附件的新条目").isEmpty(), "failed attachment published partial login");
    write(ui.chosenFile, "now available");
    click(window, "entrySave");
    idle();
    const auto saved = vault.entries(false, false, "", "带附件的新条目");
    require(saved.size() == 1 && section->property("entryId") == saved.first().toMap()["id"]
                && control("attachmentName-0")->property("text") == "unavailable.txt", "retry did not select saved login");
    // 图片草稿和已保存的附件都必须显示真实像素；删除源文件后仍能从加密库生成缩略图。
    QImage sample(480, 240, QImage::Format_RGB32);
    sample.fill(QColor("#388c93"));
    QPainter painter(&sample);
    painter.fillRect(240, 0, 240, 240, QColor("#8364ac"));
    painter.end();
    ui.chosenFile = directory + "/色卡.png";
    require(sample.save(ui.chosenFile), "image fixture failed");
    click(window, "editLogin");
    click(window, "addLoginAttachment");
    auto checkImage = [&](const QString &name) {
        auto *tile = control(name);
        waitFor([&] { return tile->property("thumbnail").toBool() && !tile->property("artwork").toString().isEmpty(); },
                "image thumbnail missing");
        const auto data = tile->property("artwork").toByteArray();
        const auto image = QImage::fromData(QByteArray::fromBase64(data.mid(data.indexOf(',') + 1)));
        require(image.width() <= 216 && image.width() == image.height() * 2 &&
                image.pixelColor(3, 3) == QColor("#388c93") && image.pixelColor(image.width() - 4, 3) == QColor("#8364ac"),
                "preview lost image pixels or aspect ratio");
    };
    checkImage("attachmentTile-1");
    click(window, "entrySave");
    idle();
    require(QFile::remove(ui.chosenFile), "unable to remove original test image");
    click(window, "nav0");
    click(window, "nav1");
    // 搜索可再次选中刚才的条目，避免依赖库的默认排序。
    control("loginSearch")->setProperty("text", "带附件的新条目");
    checkImage("attachmentTile-1");
    hover("loginValue-notes");
    if (!previews.isEmpty()) capture(window, previews + "/attachment-thumbnails.png");
    hover("attachmentTile-1");
    control("removeAttachment-1");
    if (!previews.isEmpty()) capture(window, previews + "/attachment-actions.png");
    click(window, "editLogin");
    ui.chosenFile = directory + "/not-an-image.png";
    write(ui.chosenFile, "ordinary file bytes");
    click(window, "addLoginAttachment");
    auto *broken = control("attachmentTile-2");
    waitFor([&] { return !broken->property("artwork").toString().isEmpty(); }, "damaged image lacks a type icon");
    require(!broken->property("thumbnail").toBool(), "invalid image was treated as a thumbnail");
    // 连续新增会把加号推到下一行，取消编辑同时保留两份原附件。
    for (int i = 0; i < 3; ++i)
        click(window, "addLoginAttachment");
    waitFor([&] { return control("addLoginAttachment")->mapToScene({}).y()
                         > control("attachmentTile-0")->mapToScene({}).y(); }, "attachment grid did not wrap");
    click(window, "entryCancel");
    require(!item(window->contentItem(), "attachmentTile-2") && !item(window->contentItem(), "attachmentName-2"),
            "cancel retained a staged preview");
    control("loginSearch")->setProperty("text", "");
    ui.chosenFile.clear();
}
// 添加、编辑共用表单；搜索上下文、隐藏字段和原修订在取消、保存和冲突时都应保留。
void exerciseBookmarkEdit(QQuickWindow *window, Session &vault, const QString &id, const QString &directory) {
    auto *dialog = window->findChild<QObject *>("bookmarkEditorDialog");
    require(dialog, "bookmark editor not found");
    auto openEditor = [&] {
        hoverRow(window, id);
        auto *edit = visibleItem(window, "editBookmark-" + id);
        const auto point = edit->mapToScene(edit->boundingRect().center()).toPoint();
        QTest::mouseMove(window, point, 15);
        QTest::mouseClick(window, Qt::LeftButton, {}, point);
        waitFor([&] { return dialog->property("opened").toBool(); }, "inline edit did not open");
    };
    auto original = vault.detail(true, id);
    auto *search = visibleItem(window, "bookmarkSearch");
    search->setProperty("text", QStringLiteral("示例"));
    openEditor();
    auto *name = visibleItem(window, "bookmarkName");
    require(showsDialogAction(visibleItem(window, "bookmarkSave")), "bookmark edit action missing label or icon");
    require(name->property("text") == original["title"] &&
                visibleItem(window, "bookmarkUrl")->property("text") == original["url"], "editor was not prefilled");
    name->setProperty("text", "cancelled");
    QTest::keyClick(window, Qt::Key_Escape);
    waitFor([&] { return !dialog->property("visible").toBool(); }, "editor did not cancel");
    require(vault.detail(true, id)["revision"] == original["revision"], "cancel changed revision");
    openEditor();
    original["notes"] = QStringLiteral("同步后的备注");
    require(vault.save(original), "fixture revision update failed");
    click(window, "bookmarkSave");
    require(!vault.error().isEmpty() && visibleItem(window, "bookmarkName"), "stale edit overwrote newer revision");
    QTest::keyClick(window, Qt::Key_Escape);
    waitFor([&] { return !dialog->property("visible").toBool(); }, "conflict dialog did not close");
    openEditor();
    visibleItem(window, "bookmarkName")->setProperty("text", QStringLiteral("项目示例"));
    visibleItem(window, "bookmarkUrl")->setProperty("text", "https://example.test/updated");
    if (!directory.isEmpty())
        capture(window, directory + "/edit-bookmark.png");
    click(window, "bookmarkSave");
    waitFor([&] { return !item(window->contentItem(), "bookmarkName"); }, "edit did not save");
    const auto updated = vault.detail(true, id);
    require(updated["title"] == QStringLiteral("项目示例") && updated["url"] == "https://example.test/updated" &&
            updated["parent"] == original["parent"] && updated["notes"] == original["notes"] &&
            search->property("text") == QStringLiteral("示例"), "edit lost data or search context");
    search->setProperty("text", "");
}
// 使用回环网页验证筛选全选、实际 HTTP 检测和 Markdown 导出；测试不向外部站点发起请求。
void exerciseWebTools(QQuickWindow *window, Session &vault, TestUiTools &ui, const QString &location,
                      const QString &previews) {
    QTcpServer web;
    bool delayResponse = false;
    QList<QByteArray> requests;
    QImage testIcon(24, 24, QImage::Format_ARGB32);
    testIcon.fill(Qt::transparent);
    {
        QPainter pen(&testIcon);
        pen.setRenderHint(QPainter::Antialiasing);
        pen.setPen(Qt::NoPen);
        pen.setBrush(QColor("#087766"));
        pen.drawRoundedRect(QRectF(0, 0, 24, 24), 6, 6);
        pen.setBrush(Qt::white);
        pen.drawPolygon(QPolygonF{{7, 5}, {17, 5}, {17, 19}, {12, 16}, {7, 19}});
    }
    QByteArray png;
    QBuffer buffer(&png);
    buffer.open(QIODevice::WriteOnly);
    require(testIcon.save(&buffer, "PNG"), "icon fixture encoding failed");
    require(web.listen(QHostAddress::LocalHost, 0), "web fixture failed to listen");
    QObject::connect(&web, &QTcpServer::newConnection, &web, [&] {
        auto *socket = web.nextPendingConnection();
        QObject::connect(socket, &QTcpSocket::readyRead, socket, [socket, &delayResponse, &requests, &png] {
            const auto request = socket->readAll();
            const auto path = request.split(' ').value(1);
            requests.append(path);
            if (path == "/favicon.ico") {
                socket->write("HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
                socket->disconnectFromHost();
                return;
            }
            if (path == "/" || path == "/brand.png") {
                const QByteArray body = path == "/" ? QByteArray("<head><link href='brand.png' rel='shortcut icon'></head>") : png;
                socket->write("HTTP/1.1 200 OK\r\nContent-Type: " + QByteArray(path == "/" ? "text/html" : "image/png") +
                    "\r\nContent-Length: " + QByteArray::number(body.size()) + "\r\nConnection: close\r\n\r\n" + body);
                socket->disconnectFromHost();
                return;
            }
            QTimer::singleShot(delayResponse ? 500 : 0, socket, [socket, request] {
                const QByteArray body = "Gsync test page";
                socket->write("HTTP/1.1 200 OK\r\nContent-Type: text/plain\r\nContent-Length: " +
                              QByteArray::number(body.size()) + "\r\nConnection: close\r\n\r\n");
                if (!request.startsWith("HEAD "))
                    socket->write(body);
                socket->disconnectFromHost();
            });
        });
    });
    const QString url = QStringLiteral("http://127.0.0.1:%1/guide").arg(web.serverPort());
    // 登录详情只请求站点图标，不访问含参数的登录路径；切换到未保存的草稿需立即回退到钥匙。
    require(vault.save({{"kind", "login"}, {"title", "图书馆"}, {"url", url + "?token=private"},
                        {"username", "demo"}, {"password", "fixture-only"}}), "login icon fixture failed");
    click(window, "nav1");
    visibleItem(window, "loginSearch")->setProperty("text", "图书馆");
    auto *loginIcon = visibleItem(window, "loginSiteIcon");
    waitFor([&] { return loginIcon->property("status").toInt() == 1; }, "login favicon not rendered");
    require(!item(window->contentItem(), "loginKeyIcon") && !requests.contains("/guide?token=private"),
            "login requested private path or retained fallback icon");
    if (!previews.isEmpty()) capture(window, previews + "/password-site.png");
    click(window, "addEntry");
    require(visibleItem(window, "loginKeyIcon")->property("status").toInt() == 1
            && visibleItem(window, "loginSiteIcon")->property("thumbnail").toString().isEmpty(),
            "new draft retained the saved site's icon");
    click(window, "entryCancel");
    click(window, "nav0");
    require(vault.save({{"kind","bookmark"},{"title",QStringLiteral("使用手册")},{"url",url}}), "web fixture bookmark failed");
    click(window, "openWebTools");
    auto *filter = visibleItem(window, "webToolSearch");
    require(!item(window->contentItem(), "webToolTab-ai"), "AI remained in web tools");
    // 在真正的选择列表中验证首页声明的图标。站内两条路径复用缓存，读取图标从未请求收藏正文。
    const QUrl site = vault.siteIcons()->origin(url);
    waitFor([&] { return vault.siteIcons()->lookup(site).startsWith("data:image/png;base64,"); }, "declared site icon not loaded");
    auto *iconRow = visibleItem(window, "webToolRow-" + url);
    auto *icon = iconRow->findChild<QObject *>("siteIcon");
    require(icon && !icon->property("thumbnail").toString().isEmpty() && requests.count("/brand.png") == 1 &&
            requests.count("/favicon.ico") == 1 && !requests.contains("/guide") &&
            vault.siteIcons()->origin(url + "?token=test") == site &&
            vault.siteIcons()->origin("file:///C:/secret").isEmpty(), "favicon scope or row rendering incorrect");
    if (!previews.isEmpty()) capture(window, previews + "/web-tools-overview.png");
    require(!visibleItem(window, "webToolRun")->isEnabled(), "empty selection enabled the task");
    filter->setProperty("text", QStringLiteral("使用手册"));
    click(window, "webToolSelectAll");
    require(visibleItem(window,"webToolCount")->property("text").toString().contains("1"), "filtered selection is wrong");
    filter->setProperty("text", "no-match");
    require(!visibleItem(window, "webToolSelectAll")->isEnabled() && visibleItem(window,"webToolRun")->isEnabled(),
            "filter discarded selection");
    filter->setProperty("text", "");
    if (!previews.isEmpty())
        capture(window, previews + "/web-tools.png");
    click(window, "webToolRun");
    auto *status = visibleItem(window, "webResultStatus-" + url);
    require(status->property("text").toString().contains("HTTP 200"), "web check result missing");
    click(window, "webToolBack");
    // 运行中按 Esc 保持任务可见；显式取消后在原窗口返回选择，保留同一组选项。
    delayResponse = true;
    click(window, "webToolRun");
    QTest::keyClick(window, Qt::Key_Escape);
    require(!visibleItem(window, "dialogClose")->isEnabled(), "running task can be dismissed");
    click(window, "webToolCancel");
    waitFor([&] { return visibleItem(window, "webToolCount")->property("text").toString().contains(QStringLiteral("已取消")); },
            "web task did not acknowledge cancellation");
    click(window, "webToolBack");
    delayResponse = false;
    // 各操作单击标签即可到达；来回切换保留搜索词与勾选的网址。
    filter->setProperty("text", QStringLiteral("使用手册"));
    for (const auto &key : {"html", "pdf", "check", "md"}) {
        const auto tabId = QStringLiteral("webToolTab-") + key;
        click(window, tabId);
        const auto *tab = visibleItem(window, tabId);
        auto *run = visibleItem(window, "webToolRun");
        const auto expected = QString::fromLatin1(key) == "check" ? QStringLiteral("开始检测")
                              : QStringLiteral("导出 %1").arg(tab->property("text").toString());
        // 标签文字立即改变，但 RowLayout 到下一帧才按新文案分配宽度。
        waitFor([&] { return showsDialogAction(run); }, "web tool action did not fit its visible icon and label");
        require(tab->property("checked").toBool() && run->property("text") == expected &&
                run->isEnabled() && filter->property("text") == QStringLiteral("使用手册") &&
                visibleItem(window, "webToolRow-" + url)->property("checked").toBool(),
                "tab switch lost the task, filter or selected bookmark");
        if (QString::fromLatin1(key) == "pdf" && !previews.isEmpty())
            capture(window, previews + "/web-tools-pdf.png");
    }
    if (!previews.isEmpty())
        capture(window, previews + "/web-tools-tabs.png");
    // 取消挑选目录保留选择；选定后只在本次临时目录中落盘。
    click(window, "webToolRun");
    require(!vault.busy() && visibleItem(window, "webToolRun")->isEnabled(), "cancelled folder started export");
    ui.chosenDirectory = location;
    click(window, "webToolRun");
    ui.chosenDirectory.clear();
    auto *result = visibleItem(window, "webResultStatus-" + url);
    require(result->property("text").toString().contains(".md"), "Markdown export did not finish");
    QDirIterator files(location, {"*.md"}, QDir::Files, QDirIterator::Subdirectories);
    require(files.hasNext(), "no Markdown file produced");
    // 结果出现时弹窗会按条目数调整高度，等新布局提交一帧后再按屏幕坐标点击。
    QSignalSpy frame(window, &QQuickWindow::frameSwapped);
    window->update();
    waitFor([&] { return !frame.isEmpty(); }, "result layout was not rendered");
    checkFormRow(window, {"webOutputDirectory", "webOpenDirectory"});
    BookmarkOpener opener;
    QDesktopServices::setUrlHandler("file", &opener, "capture");
    click(window, "webOpenDirectory");
    QDesktopServices::unsetUrlHandler("file");
    require(QFileInfo(opener.opened.toLocalFile()).canonicalFilePath() == QFileInfo(files.next()).canonicalPath(),
            "open directory pointed outside the exported batch");
    if (!previews.isEmpty())
        capture(window, previews + "/web-results.png");
    QTest::keyClick(window, Qt::Key_Escape);
    waitFor([&] { return !item(window->contentItem(), "webToolBack"); }, "web tools did not close");
    // 右键和更多按钮只处理命中行。检测无需再次选择，取消导出目录也不应产生任务。
    visibleItem(window, "bookmarkSearch")->setProperty("text", "使用手册");
    const auto rows = vault.entries(true, false, "", "使用手册");
    require(rows.size() == 1, "single tool fixture not found");
    const auto id = rows.first().toMap()["id"].toString();
    auto *row = visibleItem(window, "bookmarkRow-" + id);
    checkFormRow(window, {"bookmarkSearch"});
    QTest::mouseClick(window, Qt::RightButton, {}, row->mapToScene(row->boundingRect().center()).toPoint());
    auto *menu = window->findChild<QObject *>("bookmarkToolsMenu");
    auto waitForMenu = [&] {
        waitFor([&] { return menu && menu->property("opened").toBool(); }, "bookmark menu did not open");
    };
    waitForMenu();
    visibleItem(window, "bookmarkTool-check");
    for (const auto *op : {"html", "md", "pdf"})
        visibleItem(window, QStringLiteral("bookmarkTool-") + op);
    if (!previews.isEmpty()) capture(window, previews + "/bookmark-menu.png");
    QSignalSpy singleResults(&vault, &Session::webTaskFinished);
    click(window, "bookmarkTool-check");
    waitFor([&] { return !singleResults.isEmpty(); }, "row check did not run");
    if (!previews.isEmpty()) capture(window, previews + "/bookmark-check.png");
    require(visibleItem(window, "webResultStatus-" + url)->property("text").toString().contains("HTTP 200")
            && !item(window->contentItem(), "webToolBack") && !item(window->contentItem(), "webToolSearch"),
            "single check reopened the batch picker");
    QTest::keyClick(window, Qt::Key_Escape);
    waitFor([&] { return !item(window->contentItem(), "webToolCount"); }, "single result did not close");
    click(window, "bookmarkMore-" + id);
    waitForMenu();
    click(window, "bookmarkTool-html");
    waitFor([&] { return !item(window->contentItem(), "bookmarkTool-html"); }, "single menu stayed open");
    require(!vault.busy() && !item(window->contentItem(), "webToolCount"), "cancelled single export started");
    ui.chosenDirectory = location;
    click(window, "bookmarkMore-" + id);
    waitForMenu();
    click(window, "bookmarkTool-html");
    waitFor([&] { return singleResults.size() == 2; }, "row export did not run");
    ui.chosenDirectory.clear();
    require(visibleItem(window, "webResultStatus-" + url)->property("text").toString().contains(".html"),
            "single HTML export did not finish");
    QTest::keyClick(window, Qt::Key_Escape);
    waitFor([&] { return !item(window->contentItem(), "webToolCount"); }, "export result did not close");
}
} // namespace
int main(int argc, char **argv) {
    QApplication app(argc, argv);
    app.setWindowIcon(QIcon(QStringLiteral(":/Gsync.ico")));
    UiTools::configure(app);
    QTemporaryDir tmp;
    try {
        require(tmp.isValid(), "temporary profile unavailable");
        qtCheck::exerciseServiceProfiles(tmp.filePath("server-startup"));
        const auto root = pb::Path(tmp.path().toStdWString());
        // 合成另一产品的最近记录，验证客户端和浏览器宿主共用 Gsync 且不导入其他配置。
        const auto profile = pb::clientProfile(root.c_str());
        const auto other = root / L"PBsync";
        std::filesystem::create_directories(other);
        const auto previous = tmp.filePath("previous.gsync").toUtf8();
        pb::writeAtomic(other / L"last-location", pb::Bytes(previous.begin(), previous.end()));
        require(profile == root / L"Gsync" && Session(profile).location().isEmpty()
                && pb::credentialTarget(L"https://example.test/dav/").starts_with(L"Gsync/WebDAV/"),
                "client used another product's profile or credential target");
        const auto file = root / L"原生测试.gsync";
        // 错误后缀不能创建文件，也不能通过最近记录绕过文件选择器。
        auto obsolete = root / L"old.pbsync";
        try { pb::SqlVault::create(obsolete, "example-only"); }
        catch (const pb::Fault &) {}
        require(!std::filesystem::exists(obsolete) && pb::SqlVault::hasFileSuffix(root / L"CAPS.GSYNC"),
                "vault filename contract failed");
        auto oldLocation = QString::fromStdWString(obsolete.wstring()).toUtf8();
        pb::writeAtomic(root / L"last-location", pb::Bytes(oldLocation.begin(), oldLocation.end()));
        require(Session(root).location().isEmpty(), "obsolete vault was offered on the unlock page");
        auto seed = pb::SqlVault::create(file, "example-only");
        pb::Entry entry;
        entry.kind = "login";
        entry.title = "团队邮箱";
        entry.username = "design@example.test";
        entry.url = "https://mail.example.test";
        entry.password = "example-only";
        entry.notes = "用于接收项目通知。\n备用邮箱由团队管理。\n\n换行后仍与标签首行对齐。";
        auto old = pb::Vault::view(seed, root, false);
        auto id = old->save(entry);
        const pb::Bytes legacyFile{'P', 'B'};
        old->attach(id, "", "login.txt", legacyFile);
        old.reset();
        // 模拟旧客户端创建的无网址收藏。编辑与备份须保留界面已移除的备注和附件。
        auto books = pb::Vault::view(seed, root, true);
        pb::Entry legacy;
        legacy.kind = "bookmark";
        legacy.title = "旧收藏";
        legacy.notes = "旧备注";
        const auto legacyId = books->save(legacy);
        books->attach(legacyId, "", "legacy.txt", legacyFile);
        const auto attachmentId = books->attachments(legacyId).at(0).at("id").get<std::string>();
        books.reset();
        seed.reset();
        auto directory = argc > 1 ? QString::fromLocal8Bit(argv[1]) : QString{};
        checkHelloRestart(tmp.filePath("hello-fixture"), QString::fromStdWString(file.wstring()), directory);
        checkStartPage(root, QString::fromStdWString(file.wstring()), directory);
        auto where = QString::fromStdWString(file.wstring()).toUtf8();
        pb::writeAtomic(root / L"last-location", pb::Bytes(where.begin(), where.end()));
        Session vault(root);
        // 已有 last-location 的用户首次升级即可定位。当前选择优先，尚未提交的路径不覆盖最近记录。
        const auto localFolder = tmp.filePath("本地保险库");
        require(QDir().mkpath(localFolder) && vault.vaultPickerDirectory({}) == tmp.path()
                && vault.vaultPickerDirectory(QDir::toNativeSeparators(localFolder + "/test.gsync")) == localFolder
                && vault.vaultPickerDirectory({}) == tmp.path(), "current and recent vault folders were mixed");
        TestUiTools ui;
        QQmlApplicationEngine client;
        client.rootContext()->setContextProperty("vault", &vault);
        client.rootContext()->setContextProperty("systemUi", &ui);
        auto window = load(client, "Client.qml");
        checkDesktopFrame(window);
        ui.owner = window;
        // 以实际加载的资源和窗口标题验证品牌，而非只检查磁盘上的图标文件名。
        require(window->title() == QStringLiteral("Gsync") &&
                visibleItem(window, "gsyncBrandMark")->property("source").toUrl() == QUrl("qrc:/Gsync.ico"),
                "client branding missing");
        auto shot = [&](QQuickWindow *w, QString name) {
            if (!directory.isEmpty())
                capture(w, directory + "/" + name + ".png");
        };
        // 凭据和提交按钮共享一条基线，校验错误占用原标签位置，不能推动表单。
        checkFormRow(window, {"unlockPassword", "unlockSubmit"});
        shot(window, "unlock");
        click(window, "homeGenerator");
        auto slider = visibleItem(window, "lengthSlider");
        // 在默认长度下同时保留选中和未选中的样例，便于检查字符组与复制按钮的区分。
        click(window, "generatorGroup-3");
        shot(window, "generator-options");
        click(window, "generatorGroup-3");
        auto from = slider->mapToScene(QPointF(slider->width() * 0.3, slider->height() / 2)).toPoint();
        auto to = slider->mapToScene(QPointF(slider->width() * 0.9, slider->height() / 2)).toPoint();
        QTest::mousePress(window, Qt::LeftButton, {}, from);
        QTest::mouseMove(window, to);
        QTest::mouseRelease(window, Qt::LeftButton, {}, to);
        require(slider->property("value").toInt() > 40, "slider length did not follow drag");
        require(visibleItem(window, "generatorPreview")->property("text").toString().remove('\n').size() ==
                    slider->property("value").toInt(), "preview length differs from slider");
        qtCheck::checkGeneratorLayout(window, false);
        shot(window, "generator");
        // 复制失败时预览保持可重试。成功后只切换图标，不写入预览排版用的换行。
        const auto generated = visibleItem(window, "generatorPreview")->property("text").toString().remove('\n');
        auto *copy = visibleItem(window, "copyGeneratedPassword");
        ui.allowCopy = false;
        click(window, "copyGeneratedPassword");
        require(ui.copiedText.isEmpty() && copy->property("actionIcon").toInt() == 0xE8C8
                    && !visibleItem(window, "generatorFeedback")->property("text").toString().isEmpty(),
                "failed copy reported success or dismissed the generator");
        ui.allowCopy = true;
        click(window, "copyGeneratedPassword");
        require(ui.copiedText == generated && generated.size() == 64 && copy->property("actionIcon").toInt() == 0xE73E
                    && visibleItem(window, "generatorFeedback")->property("text").toString().isEmpty(),
                "copied password differs from the candidate");
        click(window, "regeneratePassword");
        require(copy->property("actionIcon").toInt() == 0xE8C8, "new candidate retained copied state");
        QTest::keyClick(window, Qt::Key_Escape);
        waitFor([&] { return !item(window->contentItem(), "lengthSlider"); }, "generator did not close on Escape");
        exercisePassword(window, "unlockPassword", true);
        click(window, "homeCreate");
        checkFormRow(window, {"formHome", "formSubmit"});
        shot(window, "create");
        exercisePassword(window, "createPassword");
        exercisePassword(window, "createConfirm");
        click(window, "formHome");
        click(window, "homeConnect");
        checkFormRow(window, {"formHome", "formSubmit"});
        shot(window, "connect");
        exercisePassword(window, "davPassword");
        click(window, "formHome");
        // 系统锁定即使发生在解锁页也必须清空旧凭据。
        visibleItem(window, "unlockPassword")->setProperty("text", "pending-input");
        vault.lock();
        auto field = visibleItem(window, "unlockPassword");
        require(field->property("text").toString().isEmpty(), "lock retained unsubmitted password");
        const auto formPosition = field->mapToScene({});
        field->setProperty("text", "incorrect");
        submitLanding(window, "unlockSubmit", {"unlockPassword", "changeVault", "homeCreate", "homeConnect",
                                              "homeGenerator"}, directory);
        waitFor([&] { return !vault.busy() && !vault.error().isEmpty(); }, "incorrect secret not rejected");
        require(field->mapToScene({}) == formPosition && field->isEnabled()
                && visibleItem(window, "unlockSubmit")->isEnabled() && !item(window->contentItem(), "submitSpinner"),
                "failed unlock moved the form or left it disabled");
        field->setProperty("text", "example-only");
        click(window, "unlockSubmit");
        waitFor([&] { return vault.opened(); }, "native vault did not unlock");
        click(window, "nav1");
        // 回收站是带文字的导航；进入、返回和清空筛选不能删除或恢复密码。
        auto *passwordTrash = visibleItem(window, "passwordTrash");
        auto *recycleFace = visibleItem(window, "recycleViewIcon");
        require(passwordTrash->property("text") == QStringLiteral("回收站")
                    && recycleFace->property("source").toUrl().fileName() == "recycle-view.svg"
                    && recycleFace->width() == 20, "recycle navigation graphic or label missing");
        const auto liveEntries = vault.entries(false, false, "", "");
        const auto deletedEntries = vault.entries(false, true, "", "");
        visibleItem(window, "loginSearch")->setProperty("text", "no-matching-entry");
        click(window, "passwordTrash");
        require(passwordTrash->property("text") == QStringLiteral("返回密码库")
                    && visibleItem(window, "loginSearch")->property("text").toString().isEmpty(),
                "recycle navigation retained an unrelated search");
        click(window, "passwordTrash");
        require(vault.entries(false, false, "", "") == liveEntries && vault.entries(false, true, "", "") == deletedEntries,
                "recycle navigation changed password entries");
        qtCheck::exercisePasswordDialogs(window, vault, QString::fromStdString(id), directory);
        // 只接收显式点击的固定系统地址，不能打开测试机设置或传递凭据。
        BookmarkOpener settings;
        QDesktopServices::setUrlHandler("ms-settings", &settings, "capture");
        qtCheck::exerciseHelloDialog(window, vault, directory);
        QDesktopServices::unsetUrlHandler("ms-settings");
        require(settings.count == 1 && settings.opened == QUrl("ms-settings:signinoptions"),
                "Hello opened an unexpected settings page");
        require(vault.detail(false, QString::fromStdString(id))["username"] == "design@example.test",
                "native entry lost");
        require(vault.detail(false, QString::fromStdString(id))["attachments"].toList().value(0).toMap()["name"] == "login.txt",
                "password attachments unavailable");
        shot(window, "passwords");
        checkToolbarArtwork(window, "openLoginWebsite");
        exerciseInlineLogin(window, vault, QString::fromStdString(id), directory);
        exerciseLoginAttachments(window, vault, ui, QString::fromStdString(id), tmp.path(), directory);
        click(window, "addEntry");
        auto title = visibleItem(window, "entryTitle");
        title->setProperty("text", "Qt 登录");
        exercisePassword(window, "entryPassword");
        click(window, "entrySave");
        waitFor([&] { return vault.entries(false, false, "", "Qt 登录").size() == 1; }, "inline save failed");
        // 连续切页不会遗留编辑器；回收站、目录、备份与网页工具共用同一个库。
        for (int i = 0; i < 2; ++i) {
            click(window, "nav0");
            click(window, "nav2");
            click(window, "nav1");
        }
        require(vault.save({{"kind", "folder"}, {"title", "团队资料"}}), "folder not created");
        auto top = vault.directory("", {});
        require(!top.value("rows").toList().isEmpty(), "bookmark directory not loaded");
        auto node = vault.entries(true, false, "", "团队资料").first().toMap();
        // 浏览树的折叠只影响导航，搜索命中文件夹时重定位树，双击才打开列表条目。
        click(window, "nav0");
        // 两个内置根和普通目录都直接提供创建按钮，标题及目标与当前目录一致。
        for (const auto &value : top.value("rows").toList()) {
            const auto rootId = value.toMap().value("id").toString();
            click(window, "folderTree-" + rootId);
            require(visibleItem(window, "newFolderHere")->property("text") == QStringLiteral("添加文件夹") &&
                    visibleItem(window, "bookmarkNew")->property("text") == QStringLiteral("添加书签"), "root actions missing");
            click(window, "newFolderHere");
            auto *field = visibleItem(window, "bookmarkName");
            waitFor([&] { return field->hasActiveFocus(); }, "root folder form not ready");
            require(!item(window->contentItem(), "bookmarkUrl"), "folder form exposed URL");
            auto *submit = visibleItem(window, "bookmarkSave");
            require(showsDialogAction(submit), "bookmark creation action missing visible icon or label");
            require(!submit->isEnabled() && !hasDismissAction(submit->parentItem()), "unexpected folder footer action");
            field->setProperty("text", "草稿");
            require(submit->isEnabled(), "folder confirmation stayed disabled");
            if (rootId == node["parent"].toString())
                shot(window, "add-folder");
            auto *close = visibleItem(window, "dialogClose");
            const auto header = close->parentItem();
            require(close->width() >= 44 && close->height() >= 30 && close->y() <= 2 &&
                    header->width() - close->x() - close->width() <= 2, "close is not in the caption corner");
            click(window, "dialogClose");
            waitFor([&] { return !item(window->contentItem(), "bookmarkName"); }, "root folder dialog still open");
            require(vault.entries(true, false, rootId, "草稿").isEmpty(), "caption close submitted the folder draft");
        }
        click(window, "folderTree-" + node["parent"].toString());
        // Ctrl+M 会在编辑区刚创建时立即展开目录列表，路径显示和实际目录 ID 不能混淆。
        visibleItem(window, "bookmarkRow-" + node["id"].toString())->forceActiveFocus(Qt::TabFocusReason);
        QTest::keyClick(window, Qt::Key_M, Qt::ControlModifier);
        auto *parentFolder = visibleItem(window, "entryParent");
        auto *foldersPopup = parentFolder->property("popup").value<QObject *>();
        checkChoicePopup(parentFolder, foldersPopup);
        require(parentFolder->property("currentValue") == node["parent"]
                && !parentFolder->property("currentText").toString().isEmpty(), "move picker lost current folder");
        QTest::keyClick(window, Qt::Key_Escape);
        click(window, "entryCancel");
        doubleClick(window, "bookmarkRow-" + QString::fromStdString(legacyId));
        auto *legacyName = visibleItem(window, "bookmarkName");
        waitFor([&] { return legacyName->hasActiveFocus(); }, "legacy bookmark editor not ready");
        legacyName->setProperty("text", QStringLiteral("旧收藏改名"));
        click(window, "bookmarkSave");
        waitFor([&] { return !item(window->contentItem(), "bookmarkName"); }, "legacy bookmark did not save");
        const QString folderId = node["id"].toString(), toolbar = node["parent"].toString();
        auto location = [&] { return visibleItem(window, "bookmarkLocation")->property("text").toString(); };
        click(window, "folderTree-" + folderId);
        require(location() == QStringLiteral("团队资料"), "folder selection did not list its contents");
        // 一次点击进入当前文件夹的书签表单；取消丢弃草稿，键盘提交只写入一条。
        click(window, "bookmarkNew");
        auto *nameField = visibleItem(window, "bookmarkName");
        waitFor([&] { return nameField->hasActiveFocus(); }, "bookmark name did not receive focus");
        require(!visibleItem(window, "bookmarkSave")->isEnabled(), "empty bookmark can be saved");
        nameField->setProperty("text", "discard");
        QTest::keyClick(window, Qt::Key_Escape);
        waitFor([&] { return !item(window->contentItem(), "bookmarkName"); }, "bookmark dialog did not close");
        require(vault.directory(folderId, {}).value("rows").toList().isEmpty(), "cancelled draft was saved");
        click(window, "bookmarkNew");
        nameField = visibleItem(window, "bookmarkName");
        // 重开时名称框可能先恢复焦点。等 onOpened 的再次聚焦完成，再用回车转到网址栏。
        auto *bookmarkEditor = window->findChild<QObject *>("bookmarkEditorDialog");
        waitFor([&] { return bookmarkEditor && bookmarkEditor->property("opened").toBool() && nameField->hasActiveFocus(); },
                "reopened bookmark dialog did not receive focus");
        require(nameField->property("text").toString().isEmpty(), "old bookmark draft survived cancel");
        nameField->setProperty("text", QStringLiteral("示例"));
        QTest::keyClick(window, Qt::Key_Return);
        auto *urlField = visibleItem(window, "bookmarkUrl");
        require(urlField->hasActiveFocus(), "Enter did not advance to bookmark address");
        urlField->setProperty("text", "https://example.test/");
        shot(window, "add-bookmark");
        QTest::keyClick(window, Qt::Key_Return);
        waitFor([&] { return !item(window->contentItem(), "bookmarkUrl"); }, "bookmark dialog did not submit");
        auto child = vault.directory(folderId, {}).value("rows").toList();
        require(child.size() == 1 && !vault.bookmarkPages().isEmpty(), "nested bookmark or web tools missing");
        auto childId = child.first().toMap()["id"].toString();
        // 指针离开时不保留按钮，进入行后两个动作可直接使用。
        QTest::mouseMove(window, QPoint(8, 10));
        waitFor([&] { return visibleItem(window, "removeBookmark-" + childId)->opacity() == 0; }, "delete visible outside the row");
        hoverRow(window, childId);
        require(visibleItem(window, "editBookmark-" + childId), "missing inline edit");
        shot(window, "bookmark-actions");
        checkToolbarArtwork(window, "newFolderHere");
        checkToolbarArtwork(window, "bookmarkNew");
        click(window, "folderToggle-" + toolbar);
        waitFor([&] { return !item(window->contentItem(), "folderTree-" + folderId); }, "folder did not collapse");
        require(location() == QStringLiteral("团队资料"), "collapse changed displayed folder");
        auto *search = visibleItem(window, "bookmarkSearch");
        search->setProperty("text", QStringLiteral("团队资料"));
        waitFor([&] { return item(window->contentItem(), "bookmarkRow-" + folderId) != nullptr; },
                "folder absent from search results");
        click(window, "bookmarkRow-" + folderId);
        require(!search->property("text").toString().isEmpty(), "single click opened a folder");
        doubleClick(window, "bookmarkRow-" + folderId);
        require(search->property("text").toString().isEmpty() && visibleItem(window, "folderTree-" + folderId),
                "search did not reveal folder ancestry");
        BookmarkOpener opener;
        QDesktopServices::setUrlHandler("https", &opener, "capture");
        waitFor([&] { return item(window->contentItem(), "bookmarkRow-" + childId) != nullptr; },
                "opening a search result did not restore folder contents");
        click(window, "bookmarkRow-" + childId);
        require(opener.count == 0 && visibleItem(window, "bookmarkList")->property("selectedId") == childId,
                "single click did not only select");
        doubleClick(window, "bookmarkRow-" + childId);
        require(opener.count == 1, "double click must open one website");
        QTest::keyClick(window, Qt::Key_Return);
        require(opener.count == 2, "Enter must open the focused bookmark");
        QDesktopServices::unsetUrlHandler("https");
        require(opener.opened == QUrl("https://example.test/"), "did not open the bookmarked URL");
        exerciseBookmarkEdit(window, vault, childId, directory);
        click(window, "newFolderHere");
        require(!item(window->contentItem(), "bookmarkUrl"), "folder dialog exposed an address field");
        visibleItem(window, "bookmarkName")->setProperty("text", QStringLiteral("项目文档"));
        click(window, "bookmarkSave");
        waitFor([&] { return !item(window->contentItem(), "bookmarkName"); },
                "folder dialog still intercepts list clicks");
        waitFor([&] { return vault.directory(folderId, {}).value("rows").toList().size() == 2; },
                "folder was not created in selected directory");
        const QString newFolder = vault.entries(true, false, "", "项目文档").first().toMap()["id"].toString();
        auto sorted = [&] { return vault.directory(folderId, {}).value("rows").toList(); };
        // 两行之间改变顺序；落在文件夹中央改变父目录。拖动期间不能误开网址。
        BookmarkOpener dragOpener;
        QDesktopServices::setUrlHandler("https", &dragOpener, "capture");
        dragRow(window, "bookmarkRow-" + newFolder, "bookmarkRow-" + childId, 0.05);
        waitFor([&] { return !vault.busy() && sorted().first().toMap()["id"] == newFolder; }, "drag before did not reorder");
        dragRow(window, "bookmarkRow-" + newFolder, "bookmarkRow-" + childId, 0.95);
        waitFor([&] { return !vault.busy() && sorted().last().toMap()["id"] == newFolder; }, "drag after did not reorder");
        dragRow(window, "bookmarkRow-" + childId, "bookmarkRow-" + newFolder);
        waitFor([&] { return !vault.busy() && vault.detail(true, childId)["parent"] == newFolder; }, "drop into list folder failed");
        doubleClick(window, "bookmarkRow-" + newFolder);
        dragRow(window, "bookmarkRow-" + childId, "folderTree-" + folderId);
        waitFor([&] { return !vault.busy() && vault.detail(true, childId)["parent"] == folderId; }, "drop into navigation tree failed");
        dragRow(window, "folderTree-" + folderId, "folderTree-" + newFolder);
        require(!vault.busy() && vault.detail(true, folderId)["parent"] == toolbar, "folder entered its descendant");
        require(dragOpener.opened.isEmpty(), "drag opened a website");
        QDesktopServices::unsetUrlHandler("https");
        click(window, "folderTree-" + folderId);
        shot(window, "bookmarks");
        // 由存储层复核循环、内置根及失效的父目录；不能依赖界面拦截。
        auto reject = [&](const QString &id, const QString &prior, const QString &target) {
            vault.placeBookmark(id, prior, target, "", false);
            waitFor([&] { return !vault.busy(); }, "invalid move did not finish");
            require(!vault.error().isEmpty(), "invalid move accepted");
            vault.clearError();
        };
        reject(folderId, toolbar, newFolder);
        reject(toolbar, "", newFolder);
        reject(childId, newFolder, toolbar);
        // 文件夹确认框应说明对子项的影响。取消不能把父目录或其中的书签移走。
        click(window, "folderTree-" + toolbar);
        hoverRow(window, folderId);
        click(window, "removeBookmark-" + folderId);
        auto *dialog = checkRemovalDialog(window, "bookmarkRemoveDialog", "confirmBookmarkRemoval");
        require(dialog->property("subject") == node["title"]
                && dialog->property("explanation").toString().contains(QStringLiteral("子文件夹")),
                "folder confirmation did not explain the effect on descendants");
        shot(window, "folder-confirm");
        click(window, "cancelRemoval");
        waitFor([&] { return !dialog->property("visible").toBool(); }, "folder cancel did not close");
        require(vault.entries(true, true, "", "").isEmpty() && vault.detail(true, childId)["parent"] == folderId,
                "cancel moved a folder or its contents");
        click(window, "folderTree-" + folderId);
        // 关闭与确认走不同分支。只在显式确认后移动，并可在回收站恢复。
        hoverRow(window, childId);
        click(window, "removeBookmark-" + childId);
        checkRemovalDialog(window, "bookmarkRemoveDialog", "confirmBookmarkRemoval");
        require(dialog->property("subject") == vault.detail(true, childId)["title"]
                && !dialog->property("explanation").toString().contains(QStringLiteral("子文件夹")),
                "bookmark confirmation kept the previous folder");
        shot(window, "bookmark-confirm");
        click(window, "dialogClose");
        waitFor([&] { return !dialog->property("visible").toBool(); }, "delete cancel did not close");
        require(vault.detail(true, childId)["parent"] == folderId, "cancel deleted item");
        hoverRow(window, childId);
        click(window, "removeBookmark-" + childId);
        waitFor([&] { return dialog->property("opened").toBool(); }, "delete confirmation did not reopen");
        require(showsDialogAction(visibleItem(window, "confirmBookmarkRemoval")), "trash action missing visible label");
        click(window, "confirmBookmarkRemoval");
        waitFor([&] { return !dialog->property("visible").toBool(); }, "delete dialog did not close");
        require(vault.entries(true, true, "", "").size() == 1, "bookmark not recycled");
        require(visibleItem(window, "recycleViewIcon")->property("source").toUrl().fileName() == "recycle-view.svg",
                "bookmark recycle destination differs from password navigation");
        click(window, "bookmarkTrash");
        require(visibleItem(window, "bookmarkTrash")->property("text") == QStringLiteral("返回收藏夹"),
                "bookmark recycle destination offered no return path");
        require(!item(window->contentItem(), "bookmarkMore-" + childId), "trash offered web tools");
        click(window, "restoreBookmark-" + childId);
        waitFor([&] { return vault.entries(true, true, "", "").isEmpty(); }, "recycle restore failed");
        click(window, "bookmarkTrash");
        exerciseWebTools(window, vault, ui, tmp.path(), directory);
        vault.exportBookmarks("", "check", {"https://unlisted.example.test/"});
        waitFor([&] { return !vault.busy(); }, "invalid export did not finish");
        require(!vault.error().isEmpty() && vault.exportProgress() < 0, "export accepted an unlisted URL");
        vault.clearError();
        click(window, "nav2");
        // 隔离桌面不注册真实浏览器宿主。模拟连接回执与较长的安装提示，再从会话刷新。
        auto *browsers = visibleItem(window, "browserConnections");
        auto simulateConnections = [&](const QStringList &labels, bool synced, int missing = -1) {
            auto states = vault.browserStates();
            require(states.size() == labels.size(), "unexpected browser count");
            for (qsizetype i = 0; i < states.size(); ++i) {
                auto channel = states.at(i).toMap();
                channel["status"] = labels.at(i);
                channel["available"] = i != missing;
                channel["synced"] = synced && i == 0;
                states[i] = channel;
            }
            browsers->setProperty("states", states);
        };
        simulateConnections({"已连接", "等待扩展连接", "未检测到浏览器"}, true, 2);
        checkConnections(window, vault.location(), false);
        require(visibleItem(window, "connectBrowser0")->property("text") == QStringLiteral("重新连接")
                && visibleItem(window, "connectBrowser1")->property("text") == QStringLiteral("连接"),
                "browser connection action ignored the sync receipt");
        // 未检测到安装的浏览器仅在本行提示，禁止触发连接或向页面底部写入错误。
        require(visibleItem(window, "connectBrowser1")->isEnabled() && !visibleItem(window, "connectBrowser2")->isEnabled()
                && visibleItem(window, "browserStatus2")->property("text") == QStringLiteral("未检测到浏览器"),
                "missing browser still offered pairing");
        click(window, "connectBrowser2");
        require(vault.error().isEmpty() && !item(window->contentItem(), "browserGuideHint"), "disabled browser opened guide");
        shot(window, "connections");
        const auto normalSize = window->size();
        window->resize(window->minimumSize());
        simulateConnections({"已关闭向导，可重新连接", "已配对 · 等待同步", "临时载入附加组件，选择 manifest.json"}, false);
        checkConnections(window, vault.location(), false);
        shot(window, "connections-small");
        window->resize(normalSize);
        vault.browserChanged();
        checkConnections(window, vault.location(), false);
        require(visibleItem(window, "browserStatus2")->property("text") == QStringLiteral("不可用")
                && !visibleItem(window, "connectBrowser2")->isEnabled(),
                "browser state was not refreshed");
        qtCheck::exerciseConnectionDialogs(window, vault);
        if (qEnvironmentVariableIsSet("PBSYNC_AI_TEST_URL"))
            qtCheck::exerciseBookmarkAI(window, vault, directory);
        auto backup = QString::fromStdWString((root / L"backup.gsync").wstring());
        vault.backup(backup, "backup-only", false);
        waitFor([&] { return !vault.busy(); }, "backup did not finish");
        auto restored = pb::SqlVault::unlock(backup.toStdWString(), "backup-only");
        auto restoredBooks = pb::Vault::view(restored, root, true);
        const auto restoredOrder = restoredBooks->directory(folderId.toStdString(), {}, 64);
        require(restoredOrder.size() == 2 && restoredOrder.front().id == newFolder.toStdString() &&
                restoredOrder.back().id == childId.toStdString(), "backup lost drag destination or order");
        const auto restoredLegacy = restoredBooks->detail(legacyId);
        require(restoredLegacy.title == "旧收藏改名" && restoredLegacy.notes == legacy.notes &&
                restoredBooks->attachment(legacyId, attachmentId) == legacyFile,
                "editing or backing up lost original bookmark data");
        // 除原有三条登录记录外还应保留站点图标样本。裁剪图标请求的来源不能改写保存的网址。
        const auto restoredLogins = pb::Vault::view(restored, root, false);
        const auto siteLogin = vault.entries(false, false, "", "图书馆");
        require(restoredLogins->entries().size() == 4 && siteLogin.size() == 1
                && restoredLogins->detail(siteLogin.first().toMap()["id"].toString().toStdString()).url.ends_with("/guide?token=private"),
                "backup lost a login or changed the original URL");
        qtCheck::exerciseWebsitePermission(window, vault);
        require(!vault.opened() && vault.detail(false, QString::fromStdString(id)).isEmpty(),
                "lock retained sensitive entry");
        // 创建路径与口令错误均须显式失败；创建成功后关闭仅属于本测试的恢复密钥窗口。
        QTimer closeRecovery;
        bool recoveryClosedByEscape = false;
        QObject::connect(&closeRecovery, &QTimer::timeout, [&] {
            auto *d = qobject_cast<QQuickWindow *>(QGuiApplication::modalWindow());
            if (!d || d->title() != QStringLiteral("保存恢复密钥") || !d->isExposed())
                return;
            // 使用临时测试库验证弹窗装饰不会取消密钥保护，只对当前独立窗口查询系统属性。
            DWORD affinity = 0;
            const bool singleClose = showsDialogHeader(d->contentItem(), d->title())
                    && !hasDismissAction(d->contentItem()) && dialogActionCount(d->contentItem()) == 1
                    && item(d->contentItem(), "copyRecoveryKey")
                    && GetWindowDisplayAffinity(reinterpret_cast<HWND>(d->winId()), &affinity)
                    && affinity == WDA_EXCLUDEFROMCAPTURE;
            QTest::keyClick(d, Qt::Key_Escape);
            recoveryClosedByEscape = singleClose && !d->isVisible();
            if (d->isVisible())
                d->close();
        });
        closeRecovery.start(40);
        ui.chosenFile = localFolder + "/created.gsync";
        // 上一步在网站授权弹窗中锁定了保险库，须等备份报告的模态遮罩退场后才能点击底层入口。
        auto *report = window->findChild<QObject *>("operationReport");
        waitFor([&] { return report && !report->property("visible").toBool() && !QGuiApplication::modalWindow(); },
                "lock left a modal report over the landing page");
        checkFormRow(window, {"unlockPassword", "unlockSubmit"});
        click(window, "homeCreate");
        checkFormRow(window, {"createPassword", "createConfirm"});
        checkVaultLocation(window, true);
        click(window, "browseVault");
        require(ui.vaultStartDirectory == tmp.path(), "new vault picker forgot the last opened directory");
        visibleItem(window, "createPassword")->setProperty("text", "created-only");
        visibleItem(window, "createConfirm")->setProperty("text", "does-not-match");
        click(window, "formSubmit");
        require(!vault.busy() && !QFileInfo::exists(ui.chosenFile) &&
                Session(root).vaultPickerDirectory({}) == tmp.path() &&
                visibleItem(window, "formFeedback")->property("text").toString().contains(QStringLiteral("不一致")),
                "mismatched confirmation was not rejected on the create page");
        visibleItem(window, "createConfirm")->setProperty("text", "created-only");
        submitLanding(window, "formSubmit", {"createPassword", "createConfirm", "browseVault", "formHome"}, directory);
        waitFor([&] { return vault.opened() && !vault.busy(); }, "new vault not created");
        require(recoveryClosedByEscape, "recovery window did not support a single close and Escape");
        require(Session(root).vaultPickerDirectory({}) == localFolder, "new local folder lost on restart");
        checkEmptyLibraries(window, directory);
        qtCheck::checkClientTray(vault, window, directory);
        // 只比较系统提供的位置。实际读写均在临时目录，配置和磁盘上的普通子目录不能自动对外发布。
        const auto documents = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
        const auto expectedRoot = QDir::toNativeSeparators(QDir(documents).filePath("Gsync/WebDAV"));
        require(!documents.isEmpty() && pb::davhost::defaultDataDirectory() == pb::Path(expectedRoot.toStdWString()),
                "WebDAV did not use the current Documents location");
        const auto initial = QDir::toNativeSeparators(tmp.filePath("Documents/Gsync/WebDAV"));
        const auto initialPath = pb::Path(initial.toStdWString());
        const auto oldConfig = other / L"webdav-directories.json";
        const pb::Bytes oldList{'[','"','o','l','d','"',']'};
        pb::writeAtomic(oldConfig, oldList);
        const auto serverProfile = root / L"server-profile";
        DavService server(serverProfile, initialPath);
        QQmlApplicationEngine serviceUi;
        serviceUi.rootContext()->setContextProperty("service", &server);
        serviceUi.rootContext()->setContextProperty("systemUi", &ui);
        serviceUi.rootContext()->setContextProperty("trayAvailable", false);
        auto davWindow = load(serviceUi, "WebDav.qml");
        // 不向用户桌面注册托盘；检查实际交给 QSystemTrayIcon 的帧与窗口状态灯。
        ServiceTray tray(server, *davWindow, true);
        QTimer resumeTimer;
        ServiceTrayMenu serviceMenu(tray, server, *davWindow, resumeTimer, [davWindow] { davWindow->show(); });
        checkDesktopFrame(davWindow);
        checkStartupToggle(davWindow, Startup::Program::Server);
        qtCheck::exerciseServicePicker(davWindow, tmp.path());
        auto *status = visibleItem(davWindow, "serviceStatus");
        auto *toggle = visibleItem(davWindow, "toggleService");
        auto *dot = visibleItem(davWindow, "serviceDot");
        const auto idleColor = dot->property("color");
        auto *trail = davWindow->findChild<QQuickItem *>("serviceTrail");
        const auto stoppedIcon = server.statusIcon();
        const auto idleTray = tray.icon().pixmap(32).toImage();
        checkTrayBounds(tray.icon());
        // 托盘单独放大。窗口和应用自身应保留 ICO 原有的留白及锁的尺寸。
        const auto idleWindow = davWindow->icon().pixmap(32).toImage();
        const auto brand = QIcon(QStringLiteral(":/Gsync.ico")).pixmap(32).toImage().convertToFormat(idleWindow.format());
        require(brand.size() == idleWindow.size() && idleWindow != idleTray
                && QGuiApplication::windowIcon().pixmap(32).toImage() == idleWindow,
                "tray sizing leaked to the application icon");
        for (int y = 0; y < brand.height() / 2; ++y)
            for (int x = 0; x < brand.width(); ++x)
                require(brand.pixelColor(x, y) == idleWindow.pixelColor(x, y), "window lost original icon padding");
        require(davWindow->title() == QStringLiteral("Gsync 同步服务") &&
                visibleItem(davWindow, "gsyncBrandMark")->property("source").toUrl() == QUrl("qrc:/Gsync.ico")
                && !idleTray.isNull(), "WebDAV branding missing");
        require(trail && !trail->isVisible() && status->property("text") == QStringLiteral("已停止"),
                "wrong idle indicator");
        checkFormRow(davWindow, {"listenAddress", "listenPort"});
        checkFormRow(davWindow, {"serviceDirectory", "browseServiceDirectory"});
        checkFormRow(davWindow, {"serviceUser", "servicePassword"});
        checkFormRow(davWindow, {"toggleService", "exitService"});
        // 按钮同时显示操作图标和文字，右侧状态灯独立于操作，不随启停切换移位。
        require(showsDialogAction(toggle) && toggle->property("actionIcon").toInt() == 0xE768
                && toggle->property("text") == QStringLiteral("启动服务"), "start action missing icon or label");
        checkFormRow(davWindow, {"davAddress-", "copyDavAddress-", "addDavDirectory"});
        auto *dataDirectory = visibleItem(davWindow, "serviceDirectory");
        require(dataDirectory->property("text") == initial && server.routes().size() == 1
                && !std::filesystem::exists(initialPath), "initial WebDAV location inherited another listing");
        shot(davWindow, "webdav-stopped");
        // 添加名称后更换数据目录，清单和未提交的输入均不得跟到新位置。
        require(server.directory("first", true) && !server.directory("WebDAV-directories.JSON", true)
                && !server.directory(".gsync-writer.lock", true), "reserved directory name accepted");
        // 地址列表变更会重建按钮。等布局提交后再按真实坐标点击。
        checkFormRow(davWindow, {"davAddress-first", "copyDavAddress-first", "removeDavDirectory-first"});
        click(davWindow, "addDavDirectory");
        visibleItem(davWindow, "davDirectoryName")->setProperty("text", "draft");
        ui.chosenDirectory = tmp.filePath(QStringLiteral("测试数据"));
        const auto selectedPath = pb::Path(ui.chosenDirectory.toStdWString());
        std::filesystem::create_directories(selectedPath / L"unrelated");
        click(davWindow, "browseServiceDirectory");
        require(dataDirectory->property("text") == QDir::toNativeSeparators(ui.chosenDirectory)
                && server.routes().size() == 1 && !item(davWindow->contentItem(), "davDirectoryName"),
                "custom WebDAV root retained old routes or draft");
        // 目录清单只接收单级名称。异常清单不得指向根目录外，也不能在错误状态覆盖配置。
        const auto bad = root / L"bad-list";
        std::filesystem::create_directories(bad);
        const auto badFile = bad / L"webdav-directories.json";
        const auto mapping = pb::Json::array({{{"name", "outside"}, {"path", initial.toStdString()}}}).dump();
        pb::writeAtomic(badFile, pb::Bytes(mapping.begin(), mapping.end()));
        server.selectRoot(QString::fromStdWString(bad.native()));
        require(!server.directoriesReady() && !server.error().isEmpty() && !server.directory("overwrite", true)
                && pb::readFile(badFile) == pb::Bytes(mapping.begin(), mapping.end()), "unsafe route mapping accepted");
        click(davWindow, "browseServiceDirectory");
        // 服务端目录行与客户端使用同一组确认与取消图标；取消输入不能创建目录。
        checkFormRow(davWindow, {"davAddress-", "copyDavAddress-", "addDavDirectory"});
        click(davWindow, "addDavDirectory");
        checkFormRow(davWindow, {"davDirectoryName", "cancelDavDirectory", "confirmDavDirectory"});
        checkActionIcon(davWindow, "cancelDavDirectory", 0xE711);
        checkActionIcon(davWindow, "confirmDavDirectory", 0xE73E);
        visibleItem(davWindow, "davDirectoryName")->setProperty("text", "draft");
        click(davWindow, "cancelDavDirectory");
        require(server.routes().size() == 1, "cancel persisted a directory");
        click(davWindow, "addDavDirectory");
        visibleItem(davWindow, "davDirectoryName")->setProperty("text", "work");
        click(davWindow, "confirmDavDirectory");
        require(server.routes().size() == 2 && !server.directory("WORK", true), "directory confirmation or uniqueness failed");
        // 手输路径并按回车，与浏览选择返回相同结果，重开后清单仍属于各自的数据目录。
        dataDirectory->forceActiveFocus();
        dataDirectory->setProperty("text", initial);
        QTest::keyClick(davWindow, Qt::Key_Return);
        require(server.root() == initial && server.routes().size() == 2
                && server.routes().last().toMap()["url"] == "/dav/first/", "manual root did not restore its list");
        click(davWindow, "browseServiceDirectory");
        require(DavService(serverProfile, selectedPath).routes().last().toMap()["url"] == "/dav/work/"
                && pb::readFile(oldConfig) == oldList, "directory list was not saved per root");
        checkFormRow(davWindow, {"davAddress-work", "copyDavAddress-work", "removeDavDirectory-work"});
        click(davWindow, "removeDavDirectory-work");
        auto *removeRoute = checkRemovalDialog(davWindow, "removeDavDialog", "confirmDavRemoval");
        require(removeRoute->property("subject") == "/dav/work/"
                && removeRoute->property("explanation").toString().contains(QStringLiteral("文件会保留")),
                "WebDAV removal did not identify the address or retained files");
        shot(davWindow, "webdav-confirm");
        click(davWindow, "dialogClose");
        // 等待模态遮罩退场后再点击底层密码框，避免关闭动画截获下一次鼠标事件。
        waitFor([&] { return !removeRoute->property("visible").toBool(); }, "route confirmation did not close");
        require(server.routes().size() == 2, "closing directory removal deleted a route");
        require(server.routes().last().toMap()["url"] == "/dav/work/", "wrong stopped URL");
        QTcpServer port;
        require(port.listen(QHostAddress::LocalHost, 0), "no test port");
        auto number = port.serverPort();
        port.close();
        exercisePassword(davWindow, "servicePassword");
        auto addressBox = visibleItem(davWindow, "listenAddress");
        int loopback = server.addresses(false).indexOf("127.0.0.1");
        require(loopback >= 0, "loopback address missing");
        // 在真实地址列表中验证下方展开、选中标记与悬停分离，Esc 不修改当前监听地址。
        const auto initialAddress = addressBox->property("currentText").toString();
        click(davWindow, "listenAddress");
        auto *popup = addressBox->property("popup").value<QObject *>();
        auto *list = checkChoicePopup(addressBox, popup);
        auto *firstOption = visibleItem(davWindow, "listenAddress-option-0");
        require(list->mapToScene({}).y() > addressBox->mapToScene({0, addressBox->height()}).y()
                && item(firstOption, "choiceCheck") && firstOption->property("text") == initialAddress,
                "address dropdown was not placed below the selected address");
        if (loopback > 0) {
            auto *next = visibleItem(davWindow, "listenAddress-option-1");
            QTest::mouseMove(davWindow, next->mapToScene(next->boundingRect().center()).toPoint());
            require(item(firstOption, "choiceCheck") && !item(next, "choiceCheck"), "hover changed selected address");
        }
        shot(davWindow, "webdav-addresses");
        auto *scroller = davWindow->findChild<QQuickItem *>("serviceScroll");
        auto *flickable = scroller ? scroller->property("contentItem").value<QQuickItem *>() : nullptr;
        require(flickable && flickable->property("boundsBehavior").isValid() && flickable->property("boundsBehavior").toInt()==0,
                "service page allowed overscroll");
        QTest::keyClick(davWindow, Qt::Key_Escape);
        require(!popup->property("visible").toBool() && addressBox->property("currentText") == initialAddress,
                "Escape changed the listening address");
        click(davWindow, "listenAddress");
        checkChoicePopup(addressBox, popup);
        QTest::keyClick(davWindow, Qt::Key_End);
        waitFor([&] { return addressBox->property("highlightedIndex").toInt() == loopback; },
                "keyboard did not reach loopback");
        click(davWindow, "listenAddress-option-" + QString::number(loopback));
        require(addressBox->property("currentText").toString() == "127.0.0.1",
                "loopback selection did not reach the combo box");
        visibleItem(davWindow, "listenPort")->setProperty("text", QString::number(number));
        visibleItem(davWindow, "serviceUser")->setProperty("text", "test-user");
        visibleItem(davWindow, "servicePassword")->setProperty("text", "test-server");
        const auto labelPosition = status->mapToScene({});
        const auto dotCenter = dot->mapToScene(dot->boundingRect().center());
        const auto toggleSize = toggle->size();
        // 复制仅保留在主窗口的目录行。托盘无论服务状态如何，都不应注册地址复制命令。
        for (auto *action : serviceMenu.actions())
            require(!action->text().contains("复制"), "service tray retained a copy action");
        // 从托盘启动使用当前回环表单，并撤销登录重试。
        resumeTimer.start(30000);
        qtCheck::clickTray(tray, serviceMenu, "启动服务", directory, "server-tray-idle");
        require(!resumeTimer.isActive() && qtCheck::trayAction(serviceMenu, "停止服务")->isEnabled(),
                "tray start did not update available actions");
        require(server.running(), qPrintable(server.error()));
        // 运行状态紧跟启停按钮，标题栏不再单独显示状态。
        checkFormRow(davWindow, {"toggleService", "exitService"});
        require(showsDialogAction(toggle) && toggle->property("actionIcon").toInt() == 0xE71A
                && toggle->property("text") == QStringLiteral("停止服务") && toggle->size() == toggleSize,
                "stop action lost its icon, label or button size");
        auto *badge = visibleItem(davWindow, "serviceBadge");
        const auto toggleRect = toggle->mapRectToScene(QRectF(QPointF{}, toggle->size()));
        const auto badgeRect = badge->mapRectToScene(QRectF(QPointF{}, badge->size()));
        require(badgeRect.left() - toggleRect.right() == 12
                && qAbs(badgeRect.center().y() - toggleRect.center().y()) <= 1
                && davWindow->property("captionActionWidth").toReal() == 0, "status is not next to the stop button");
        server.selectRoot(initial);
        require(server.root() == QDir::toNativeSeparators(ui.chosenDirectory)
                && QDir(ui.chosenDirectory + "/work").exists() && !std::filesystem::exists(initialPath / L"work"),
                "WebDAV did not isolate data from the config directory");
        // 静态窗口图标只改变右下角标记，品牌主体在运行和停止时保持一致。
        const auto activeWindowIcon = davWindow->icon().pixmap(32).toImage();
        require(activeWindowIcon.copy(0, 0, 32, 16) == idleWindow.copy(0, 0, 32, 16) && activeWindowIcon != idleWindow,
                "window brand or status badge lost");
        checkTrayBounds(tray.icon());
        const auto runningColor = status->property("color");
        require(status->property("text") == QStringLiteral("运行中") && server.statusIcon() != stoppedIcon
                && !dot->isVisible() && trail->isVisible() && trail->size() == QSizeF(18, 18) && runningColor != idleColor
                && QLineF(trail->mapToScene(trail->boundingRect().center()), dotCenter).length() < 0.01
                && trail->mapRectToScene(trail->boundingRect()).right() < labelPosition.x(),
                "service indicator missing, off center or overlapping the label");
        checkServiceRotation(davWindow, server, tray, trail);
        require(status->mapToScene({}) == labelPosition && toggle->mapToScene({}) == toggleRect.topLeft(),
                "service rotation moved the label or button");
        QUrl stoppingIcon;
        bool showedStopping = false;
        QObject::connect(&server, &DavService::changed, davWindow, [&] {
            // 停止可能很快完成，在状态通知时检查过渡提示和防重复点击。
            if (server.stopping()) {
                stoppingIcon = server.statusIcon();
                const auto color = dot->property("color");
                showedStopping = !toggle->isEnabled() && !trail->isVisible() && dot->isVisible()
                    && color != idleColor && color != runningColor && status->property("text") == QStringLiteral("正在停止");
            }
        });
        const QString address = server.routes().last().toMap()["url"].toString();
        require(address.startsWith("http://127.0.0.1:"), "server URL is not reachable");
        shot(davWindow, "webdav");
        click(window, "homeConnect");
        checkFormRow(window, {"formHome", "formSubmit"});
        visibleItem(window, "davUrl")->setProperty("text", address);
        visibleItem(window, "davUser")->setProperty("text", "test-user");
        visibleItem(window, "davPassword")->setProperty("text", "wrong");
        submitLanding(window, "formSubmit", {"davUrl", "davUser", "davPassword", "formHome"}, directory);
        waitFor([&] { return !vault.busy(); }, "auth timeout");
        require(!vault.error().isEmpty() && visibleItem(window, "formFeedback")->property("text") == vault.error(),
                "wrong server password did not produce inline feedback");
        bool exists = true;
        QObject::connect(&vault, &Session::connected, [&](bool found, const QString &) { exists = found; });
        visibleItem(window, "davPassword")->setProperty("text", "test-server");
        click(window, "formSubmit");
        waitFor([&] { return !vault.busy(); }, "probe timeout");
        require(!exists && vault.error().isEmpty(), "new directory not empty");
        require(visibleItem(window, "createPath")->property("text") == address
                && !item(window->contentItem(), "browseVault"), "remote creation offered a local file");
        shot(window, "create-remote");
        visibleItem(window, "createPassword")->setProperty("text", "remote-only");
        visibleItem(window, "createConfirm")->setProperty("text", "remote-only");
        click(window, "formSubmit");
        waitFor([&] { return vault.opened() && !vault.busy(); }, "remote create failed");
        vault.lock();
        vault.inspect(address, "test-user", "test-server");
        waitFor([&] { return !vault.busy(); }, "probe timeout");
        require(exists, "remote manifest missing");
        require(visibleItem(window, "unlockPath")->property("text") == address,
                "remote unlock changed address separators");
        shot(window, "unlock-remote");
        visibleItem(window, "unlockPassword")->setProperty("text", "remote-only");
        click(window, "unlockSubmit");
        waitFor([&] { return vault.opened() && !vault.busy(); }, "remote unlock failed");
        click(window, "nav2");
        checkConnections(window, address, true);
        shot(window, "connections-remote");
        click(window, "connectWebDav");
        checkFormRow(window, {"formHome", "formSubmit"});
        click(window, "formHome");
        require(vault.opened() && vault.location() == address, "canceling a server switch lost the current vault");
        vault.lock();
        // 远端可以成为最近库，但从 WebDAV 转回本地时仍须定位到上一个本地目录。
        require(Session(root).vaultPickerDirectory(address) == localFolder, "WebDAV replaced the local picker directory");
        // 服务端的本机记忆独立于客户端。点主页后重进连接表单可沿用地址，但不能沿用密码。
        checkFormRow(window, {"formHome", "formSubmit"});
        visibleItem(window, "davPassword")->setProperty("text", "discard-test-input");
        click(window, "formHome");
        click(window, "startConnect");
        require(visibleItem(window, "davUrl")->property("text") == address &&
                visibleItem(window, "davPassword")->property("text").toString().isEmpty(),
                "home lost the recent address or retained a secret");
        click(window, "formHome");
        qtCheck::exerciseLocalSync(window, vault, server, localFolder, directory);
        qtCheck::clickTray(tray, serviceMenu, "停止服务", directory, "server-tray-running");
        if (server.stopping())
            require(!qtCheck::trayAction(serviceMenu, "停止服务")->isEnabled(), "tray allowed a second stop");
        waitFor([&] { return !server.running(); }, "server did not stop");
        require(qtCheck::trayAction(serviceMenu, "启动服务")->isEnabled(), "tray did not restore start");
        QTest::qWait(380);
        require(tray.icon().pixmap(32).toImage() == idleTray, "tray kept animating after stop");
        require(showedStopping && !stoppingIcon.isEmpty() && stoppingIcon != stoppedIcon, "stopping indicator missing");
        require(!trail->isVisible() && dot->isVisible() && dot->property("color") == idleColor
                && status->property("text") == QStringLiteral("已停止") && toggle->isEnabled()
                && toggle->property("actionIcon").toInt() == 0xE768 && toggle->property("text") == QStringLiteral("启动服务"),
                "stop did not restore idle indicator");
        require(server.directory("work", false), "remove route failed");
        require(DavService(serverProfile, selectedPath).routes().size() == 1 && QDir(ui.chosenDirectory + "/work").exists()
                && DavService(serverProfile, initialPath).routes().size() == 2, "removing address changed another root or erased data");
        // 重新选择时旧草稿必须清除。已保存的凭据只显示占位文字，不让眼睛按钮显示明文。
        auto *user = visibleItem(davWindow, "serviceUser");
        auto *pass = visibleItem(davWindow, "servicePassword");
        require(pass->property("text").toString().isEmpty() && pass->property("placeholderText").toString().contains("已保存"),
                "stored password remained in editor");
        pass->setProperty("text", "unsaved-draft");
        server.selectRoot(initial);
        require(user->property("text").toString().isEmpty() && pass->property("text").toString().isEmpty(),
                "credentials leaked to another folder");
        server.selectRoot(QDir::toNativeSeparators(ui.chosenDirectory));
        require(user->property("text") == "test-user" && pass->property("text").toString().isEmpty()
                && addressBox->property("currentText") == "127.0.0.1"
                && visibleItem(davWindow, "listenPort")->property("text").toInt() == number,
                "saved directory did not restore account and endpoint");
        shot(davWindow, "webdav-saved");
        puts("Qt Fluent vault, generator, editor, backup, WebDAV and lock checks passed");
        return 0;
    } catch (const std::exception &e) {
        fprintf(stderr, "Qt check failed: %s\n", e.what());
        return 1;
    }
}

#include "qt_windows_check.moc"
