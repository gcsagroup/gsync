// 在真实 Qt 窗口中检查各业务弹窗。连接向导使用配对层的状态信号，不操作本机浏览器配置。
#include "session.hpp"
#include "credential_prompt.hpp"
#include "qt_dialog_checks.hpp"
#include "qt_ui_checks.hpp"
#include "ui_tools.hpp"
#include <QGuiApplication>
#include <QSignalSpy>
#include <QTimer>
#include <thread>

namespace qtCheck {
namespace {
QObject *openedDialog(QObject *owner, const QString &name, int expectedActions = 1) {
    QObject *dialog = nullptr;
    waitFor([&] {
        for (auto *candidate : owner->findChildren<QObject *>(name)) {
            if (candidate->property("opened").toBool()) {
                dialog = candidate;
                return true;
            }
        }
        return false;
    }, qPrintable(name));
    auto *header = dialog->property("header").value<QQuickItem *>();
    auto *close = header ? item(header, "dialogClose") : nullptr;
    require(close && close->isEnabled() && showsDialogHeader(header, dialog->property("title").toString()),
            "caption text and close button are not aligned");
    int actions = 0;
    for (const auto name : {"contentItem", "footer"}) {
        auto *part = dialog->property(name).value<QQuickItem *>();
        require(!part || !hasDismissAction(part), "dialog has a second close action");
        const int found = dialogActionCount(part);
        require(found >= 0, "dialog action label or icon clipped");
        actions += found;
    }
    require(actions == expectedActions, "unexpected visible dialog actions");
    return dialog;
}
void dismiss(QQuickWindow *window, QObject *dialog, bool escape = false) {
    if (escape)
        QTest::keyClick(window, Qt::Key_Escape);
    else
        click(window, "dialogClose");
    waitFor([&] { return !dialog->property("visible").toBool(); }, "dialog stayed open");
}
}

void checkGeneratorLayout(QQuickWindow *window, bool editing) {
    // 编辑器由 Loader 动态创建，弹窗对象属于密码框，视觉上才挂在主窗口的遮罩层。
    QObject *owner = window;
    if (editing)
        owner = visibleItem(window, "entryPassword");
    auto *dialog = openedDialog(owner, "generatorDialog");
    auto *preview = visibleItem(window, "generatorPreview");
    auto *panel = visibleItem(window, "generatorPanel");
    auto *refresh = visibleItem(window, "regeneratePassword");
    auto *slider = visibleItem(window, "lengthSlider");
    require((item(panel, "copyGeneratedPassword") != nullptr) == editing, "generator actions mismatch");
    const auto origin = slider->mapToScene({});
    const auto size = panel->size();
    // 以排版后的文字尺寸为准，既不能溢出预览，也不能靠裁切隐藏最后几个字符。
    auto check = [&](int length) {
        QSignalSpy frame(window, &QQuickWindow::frameSwapped);
        window->update();
        waitFor([&] { return !frame.isEmpty(); }, "generator frame missing");
        const auto raw = dialog->property("candidate").toString();
        const auto lines = preview->property("text").toString().split('\n');
        const int expected = length <= 32 ? 1 : 2;
        require(raw.size() == length && lines.join(QString{}) == raw && lines.size() == expected
                && qAbs(lines.front().size() - lines.back().size()) <= 1
                && preview->property("lineCount").toInt() == expected && !preview->property("truncated").toBool(),
                "generator preview split, clipped or modified a password");
        require(preview->property("contentHeight").toReal() <= preview->height()
                && preview->property("contentWidth").toReal() <= preview->width() + 1
                && preview->mapToItem(panel, QPointF(preview->width(), 0)).x() < refresh->mapToItem(panel, QPointF{}).x()
                && size == panel->size() && slider->mapToScene({}) == origin,
                "generator text overflowed or controls moved");
    };
    for (int length : {8, 32, 33, 63, 64}) {
        slider->setProperty("value", length);
        check(length);
    }
    // 主动覆盖最宽字符和文本换行边界，不依赖随机生成的样本是否恰好复现。
    dialog->setProperty("candidate", QString(64, 'W'));
    check(64);
    click(window, "regeneratePassword");
    check(64);
}

void exercisePasswordDialogs(QQuickWindow *window, Session &vault, const QString &id) {
    const auto original = vault.detail(false, id);
    auto *heading = visibleItem(window, "loginHeading");
    QTest::mouseMove(window, heading->mapToScene(heading->boundingRect().center()).toPoint());
    click(window, "removeLogin");
    auto *remove = openedDialog(window, "removeLoginDialog");
    require(remove->property("entryId") == id && remove->property("entryTitle") == original["title"],
            "login removal did not identify its target");
    dismiss(window, remove);
    require(vault.detail(false, id) == original && vault.entries(false, true, "", "").isEmpty(), "close removed login");

    click(window, "editLogin");
    const auto previous = visibleItem(window, "entryPassword")->property("text");
    // Loader 切换表单后等首帧布局，再按新位置点击输入框尾部的骰子。
    QSignalSpy rendered(window, &QQuickWindow::frameSwapped);
    window->update();
    waitFor([&] { return !rendered.isEmpty(); }, "password edit frame missing");
    click(window, "entryPasswordGenerator");
    auto *use = visibleItem(window, "useGeneratedPassword");
    require(showsDialogAction(use) && showsDialogHeader(window->contentItem(), QStringLiteral("密码生成器")),
            "entry generator caption or action missing");
    checkGeneratorLayout(window, true);
    click(window, "dialogClose");
    waitFor([&] { return !item(window->contentItem(), "generatorPreview"); }, "entry generator did not close");
    require(visibleItem(window, "entryPassword")->property("text") == previous, "close applied generated password");
    // 独立验证确认路径，预览中的分行不能成为密码的一部分。
    click(window, "entryPasswordGenerator");
    auto *generator = openedDialog(visibleItem(window, "entryPassword"), "generatorDialog");
    visibleItem(window, "lengthSlider")->setProperty("value", 64);
    const auto candidate = generator->property("candidate").toString();
    click(window, "useGeneratedPassword");
    waitFor([&] { return !generator->property("visible").toBool(); }, "generator stayed open after confirmation");
    require(candidate.size() == 64 && !candidate.contains('\n')
            && visibleItem(window, "entryPassword")->property("text") == candidate, "preview formatting entered draft");
    click(window, "entryCancel");

    click(window, "helloSettings");
    auto *hello = openedDialog(window, "helloPrompt");
    visibleItem(window, "helloPassword")->setProperty("text", "discard-test-input");
    dismiss(window, hello, true);
    click(window, "helloSettings");
    hello = openedDialog(window, "helloPrompt");
    require(!vault.hello() && visibleItem(window, "helloPassword")->property("text").toString().isEmpty(),
            "dismissed Hello prompt retained a credential or enabled Hello");
    dismiss(window, hello);
}

void exerciseConnectionDialogs(QQuickWindow *window, Session &vault) {
    const auto location = vault.location();
    for (const auto button : {"backupVault", "restoreFileVault", "restoreRemoteVault", "recoveryVault"}) {
        click(window, button);
        auto *dialog = openedDialog(window, "vaultOperation");
        auto *secret = visibleItem(window, "vaultOperationSecret");
        require(secret->property("text").toString().isEmpty(), "operation reused previous password");
        secret->setProperty("text", "temporary-input");
        require(showsDialogAction(visibleItem(window, "confirmVaultOperation")), "vault action missing visible label");
        dismiss(window, dialog);
        require(!vault.busy() && vault.location() == location && secret->property("text").toString().isEmpty(),
                "dismissal started an operation or retained a password");
    }
    for (int browser = 0; browser < 3; ++browser) {
        for (const auto step : {"start", "load", "wait", "done", "expired"}) {
            vault.guideStep(browser, step, QStringLiteral("test-extension"));
            const auto state = QString::fromLatin1(step);
            const int actions = state == "done" ? 0 : state == "expired" ? 1 : 2;
            auto *guide = openedDialog(window, "browserGuide", actions);
            require(guide->property("step").toString() == step, "browser wizard displayed wrong step");
            dismiss(window, guide, browser == 2);
        }
    }
    vault.notice(QStringLiteral("测试操作完成"));
    auto *report = openedDialog(window, "operationReport", 0);
    dismiss(window, report);
    require(report->property("body").toString().isEmpty(), "dismissed report kept its content");
}

void exerciseWebsitePermission(QQuickWindow *window, Session &vault) {
    enum Choice { Caption, Escape, Allow, Lock };
    for (Choice choice : {Caption, Escape, Allow, Lock}) {
        bool checked = false;
        const QString origin = QStringLiteral("https://accounts.example.test");
        QTimer probe;
        QObject::connect(&probe, &QTimer::timeout, [&] {
            auto *dialog = qobject_cast<QQuickWindow *>(QGuiApplication::modalWindow());
            if (!dialog || !dialog->isExposed() || dialog->title() != QStringLiteral("授权网站凭据"))
                return;
            probe.stop();
            auto *button = item(dialog->contentItem(), "allowWebsite");
            checked = button && showsDialogAction(button) && showsDialogHeader(dialog->contentItem(), dialog->title())
                      && !hasDismissAction(dialog->contentItem());
            // 窗口初始焦点不能让 Enter 误授权；只有主动点击对勾才返回允许。
            QTest::keyClick(dialog, Qt::Key_Return);
            checked = checked && dialog->isVisible();
            if (!checked)
                dialog->close();
            else if (choice == Caption)
                click(dialog, "dialogClose");
            else if (choice == Escape)
                QTest::keyClick(dialog, Qt::Key_Escape);
            else if (choice == Lock)
                vault.lock();
            else
                click(dialog, "allowWebsite");
            checked = checked && !dialog->isVisible();
            if (dialog->isVisible())
                dialog->close();
        });
        probe.start(30);
        const bool allowed = askWebsiteAccess(vault, window, QStringLiteral("Edge"), origin);
        require(checked && allowed == (choice == Allow), "website authorization did not require explicit consent");
    }
}

void exerciseFilePickers() {
    UiTools ui;
    enum Picker { Open, Save, Folder, OpenVault, SaveVault };
    for (Picker picker : {Open, Save, Folder, OpenVault, SaveVault}) {
        // 原生文件对话框拥有自己的消息循环。在隔离桌面上仅关闭属于本测试进程、标题匹配的窗口。
        const QString title = picker == Folder ? QStringLiteral("选择目录") : QStringLiteral("测试文件选择");
        bool dismissed = false;
        std::jthread closer([&](std::stop_token stop) {
            const auto caption = title.toStdWString();
            while (!stop.stop_requested()) {
                auto dialog = FindWindowW(L"#32770", caption.c_str());
                DWORD pid = 0;
                if (dialog && GetWindowThreadProcessId(dialog, &pid) && pid == GetCurrentProcessId()
                        && IsWindowVisible(dialog)) {
                    dismissed = PostMessageW(dialog, WM_CLOSE, 0, 0) != FALSE;
                    return;
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(40));
            }
        });
        const auto path = picker == Folder ? ui.chooseFolder({})
            : picker == OpenVault || picker == SaveVault ? ui.chooseVault(picker == SaveVault, title)
            : ui.chooseFile(picker == Save, title, "*");
        closer.request_stop();
        closer.join();
        require(dismissed && path.isEmpty(), "closing a system picker returned a path");
    }
}
}
