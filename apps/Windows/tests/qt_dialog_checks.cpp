// 在真实 Qt 窗口中检查各业务弹窗。连接向导使用配对层的状态信号，不操作本机浏览器配置。
#include "session.hpp"
#include "browser_test_registry.hpp"
#include "credential_prompt.hpp"
#include "dialog_window.hpp"
#include "recovery_view.hpp"
#include "qt_dialog_checks.hpp"
#include "qt_ui_checks.hpp"
#include "ui_tools.hpp"
#include <commctrl.h>
#include <QColor>
#include <QDir>
#include <QFile>
#include <QGuiApplication>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTimer>
#include <QScopeGuard>
#include <QScreen>
#include <algorithm>

namespace qtCheck {
namespace {
QObject *dialogWithHeader(QObject *owner, const QString &name) {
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
    return dialog;
}
// 普通表单只在标题栏提供关闭入口，二次确认才需要明确的取消操作。
QObject *openedDialog(QObject *owner, const QString &name, int expectedActions = 1) {
    auto *dialog = dialogWithHeader(owner, name);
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

QObject *checkRemovalDialog(QQuickWindow *window, const QString &name, const QString &actionName) {
    auto *dialog = dialogWithHeader(window, name);
    auto *target = visibleItem(window, "confirmationTarget");
    auto *effect = visibleItem(window, "confirmationEffect");
    auto *footer = dialog->property("footer").value<QQuickItem *>();
    auto *cancel = visibleItem(window, "cancelRemoval");
    auto *submit = visibleItem(window, actionName);
    require(dialog->property("modal").toBool() && !target->property("text").toString().isEmpty()
            && !effect->property("text").toString().isEmpty() && !effect->property("truncated").toBool(),
            "confirmation missing target or consequences");
    // 具体动作由标题和正文说明。客户端和服务端均默认聚焦取消，右侧固定为对勾和「确认」。
    require(footer && dialogActionCount(footer) == 2 && cancel->hasFocus()
            && cancel->property("text") == QStringLiteral("取消") && submit->property("highlighted").toBool()
            && submit->property("text") == QStringLiteral("确认") && submit->property("actionIcon").toInt() == 0xE73E
            && cancel->height() == submit->height() && cancel->x() + cancel->width() < submit->x()
            && effect->mapToScene({0, effect->height()}).y() < submit->mapToScene({}).y(),
            "confirmation actions overlapped, missing labels or unsafe default focus");
    return dialog;
}

void checkGeneratorLayout(QQuickWindow *window, bool editing) {
    // 编辑器由 Loader 动态创建，弹窗对象属于密码框，视觉上才挂在主窗口的遮罩层。
    QObject *owner = window;
    if (editing)
        owner = visibleItem(window, "entryPassword");
    auto *dialog = openedDialog(owner, "generatorDialog", editing ? 2 : 1);
    auto *preview = visibleItem(window, "generatorPreview");
    auto *panel = visibleItem(window, "generatorPanel");
    auto *refresh = visibleItem(window, "regeneratePassword");
    auto *slider = visibleItem(window, "lengthSlider");
    auto *copy = visibleItem(window, "copyGeneratedPassword");
    auto *use = item(window->contentItem(), "useGeneratedPassword");
    auto *option = visibleItem(window, "generatorGroup-0");
    require(!item(panel, "copyGeneratedPassword") && item(panel, "regeneratePassword")
            && copy->property("text") == QStringLiteral("复制密码") && !copy->property("highlighted").toBool()
            && showsDialogAction(copy)
            && copy->mapToScene({}).y() > option->mapToScene({0, option->height()}).y()
            && bool(use) == editing, "generator copy action misplaced");
    if (editing)
        require(use->property("text") == QStringLiteral("确认") && use->property("highlighted").toBool()
                && copy->y() == use->y() && copy->height() == use->height()
                && copy->x() + copy->width() < use->x(), "editor generator actions overlapped");
    // 两个入口都用深色表示选中。取消任意组后，文字仍居中，不能为勾选图标预留位置。
    auto groupColor = [](QQuickItem *group) {
        auto *background = group->property("background").value<QQuickItem *>();
        auto *label = group->property("contentItem").value<QQuickItem *>();
        require(background && label && !group->property("indicator").value<QQuickItem *>()
                && qAbs(label->x() + label->width() / 2 - group->width() / 2) < 1
                && qAbs(label->y() + label->height() / 2 - group->height() / 2) < 1
                && label->property("leftPadding") == label->property("rightPadding"),
                "generator group has an indicator or an off-center label");
        return background->property("color").value<QColor>();
    };
    const auto selected = groupColor(option);
    for (int i : {3, 2, 1}) {
        const auto name = "generatorGroup-" + QString::number(i);
        auto *group = visibleItem(window, name);
        click(window, name);
        require(!group->property("checked").toBool() && groupColor(group).lightness() > selected.lightness(),
                "unchecked generator group should be lighter");
    }
    // 只剩小写时不能再取消，重新选回其余组后恢复默认组合。
    const auto lower = dialog->property("candidate").toString();
    click(window, "generatorGroup-0");
    require(dialog->property("groups").toInt() == 1 && option->property("checked").toBool()
            && !lower.isEmpty() && lower == dialog->property("candidate").toString()
            && std::all_of(lower.cbegin(), lower.cend(), [](QChar c) { return c.isLower(); }),
            "generator allowed zero groups or used unchecked characters");
    for (int i : {1, 2, 3})
        click(window, "generatorGroup-" + QString::number(i));
    require(dialog->property("groups").toInt() == 15, "generator groups did not toggle back on");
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

void exercisePasswordDialogs(QQuickWindow *window, Session &vault, const QString &id, const QString &previews) {
    const auto original = vault.detail(false, id);
    // 指针远离标题时仍能看见两个动作，中心线分别与下方打开网址、复制网址对齐。
    auto center = [&](const QString &name) {
        auto *control = visibleItem(window, name);
        return control->mapToScene({control->width() / 2, control->height() / 2});
    };
    QTest::mouseMove(window, center("loginValue-url").toPoint());
    waitFor([&] { return qAbs(center("editLogin").x() - center("openLoginWebsite").x()) <= 1
                      && qAbs(center("removeLogin").x() - center("copyLogin-url").x()) <= 1; },
            "login header actions not aligned with field actions");
    require(visibleItem(window, "removeLogin")->opacity() == 1 && visibleItem(window, "editLogin")->opacity() == 1,
            "login actions hidden until hover");
    click(window, "removeLogin");
    auto *remove = checkRemovalDialog(window, "removeLoginDialog", "confirmLoginRemoval");
    require(remove->property("entryId") == id && remove->property("entryTitle") == original["title"],
            "login removal did not identify its target");
    // 只替换弹窗的显示名称。含标签的超长标题应按纯文本换行，不能盖住说明或把操作挤出窗口。
    auto *target = visibleItem(window, "confirmationTarget");
    const auto longTitle = QStringLiteral("<b>") + QString(360, 'W') + QStringLiteral("</b>");
    remove->setProperty("entryTitle", longTitle);
    waitFor([&] { return target->property("truncated").toBool(); }, "long confirmation name did not elide");
    auto *submit = visibleItem(window, "confirmLoginRemoval");
    require(target->property("text") == longTitle && target->property("textFormat").toInt() == Qt::PlainText
            && target->property("lineCount").toInt() <= 3
            && submit->mapToScene({submit->width(), submit->height()}).y() < window->height(),
            "long confirmation name hid actions or used rich text");
    // 删除图标打开确认框后，直接回车不能误删密码。
    QTest::keyClick(window, Qt::Key_Return);
    waitFor([&] { return !remove->property("visible").toBool(); }, "Enter did not cancel password removal");
    require(vault.detail(false, id) == original && vault.entries(false, true, "", "").isEmpty(), "Enter removed login");

    click(window, "editLogin");
    require(!item(window->contentItem(), "removeLogin") && !item(window->contentItem(), "editLogin"),
            "view actions stayed visible while editing");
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
    if (!previews.isEmpty())
        require(window->grabWindow().save(previews + "/generator-editor.png"), "generator preview capture failed");
    click(window, "copyGeneratedPassword");
    require(visibleItem(window, "copyGeneratedPassword")->property("actionIcon").toInt() == 0xE73E
            && visibleItem(window, "entryPassword")->property("text") == previous,
            "copy closed the generator or applied a candidate");
    click(window, "dialogClose");
    waitFor([&] { return !item(window->contentItem(), "generatorPreview"); }, "entry generator did not close");
    require(visibleItem(window, "entryPassword")->property("text") == previous, "close applied generated password");
    // 独立验证确认路径，预览中的分行不能成为密码的一部分。
    click(window, "entryPasswordGenerator");
    auto *generator = openedDialog(visibleItem(window, "entryPassword"), "generatorDialog", 2);
    visibleItem(window, "lengthSlider")->setProperty("value", 64);
    const auto candidate = generator->property("candidate").toString();
    click(window, "useGeneratedPassword");
    waitFor([&] { return !generator->property("visible").toBool(); }, "generator stayed open after confirmation");
    require(candidate.size() == 64 && !candidate.contains('\n')
            && visibleItem(window, "entryPassword")->property("text") == candidate, "preview formatting entered draft");
    click(window, "entryCancel");
}

void exerciseHelloDialog(QQuickWindow *window, Session &vault, const QString &previews) {
    // 真正的只读检查不得触发系统验证、切换全页忙碌状态或把错误放到被遮挡的列表中。
    QSignalSpy results(&vault, &Session::helloSetupFinished);
    auto waitForCheck = [&] {
        waitFor([&] { return !results.isEmpty(); }, "Hello availability check did not finish");
        const auto result = results.takeLast();
        require(!vault.hello() && !vault.busy() && vault.error().isEmpty(), "Hello check changed vault state");
        if (!result[0].toString().isEmpty()) {
            require(!item(window->contentItem(), "helloPassword")
                    && visibleItem(window, "helloFeedback")->property("text") == result[0]
                    && bool(item(window->contentItem(), "helloSignInOptions")) == result[1].toBool(),
                    "Hello unavailability requested a password or hid the reason");
        }
        return result[1].toBool();
    };
    click(window, "helloSettings");
    auto *hello = dialogWithHeader(window, "helloPrompt");
    // 已配置 Hello 的机器也覆盖缺少登录方式的界面。模拟检查回执不提供密钥或成功授权。
    if (!waitForCheck())
        vault.helloSetupFinished(QStringLiteral("请先在登录选项中设置 Windows Hello。"), true);
    auto frame = [&] {
        QSignalSpy rendered(window, &QQuickWindow::frameSwapped);
        window->update();
        waitFor([&] { return !rendered.isEmpty(); }, "Hello prompt did not render");
    };
    frame();
    openedDialog(window, "helloPrompt", 2);
    require(!visibleItem(window, "helloFeedback")->property("truncated").toBool(),
            "Hello setup instructions were clipped");
    if (!previews.isEmpty())
        require(window->grabWindow().save(previews + "/hello-setup.png"), "Hello setup preview failed");
    // 设置地址由测试进程拦截。用另一个真实顶层窗口模拟离开和返回，只允许返回时预检一次。
    QWindow other;
    other.resize(240, 120);
    auto switchAwayAndBack = [&] {
        other.show();
        other.requestActivate();
        waitFor([&] { return other.isActive() && !window->isActive(); }, "Hello window did not lose focus");
        require(results.isEmpty(), "Hello checked before returning from settings");
        other.hide();
        window->requestActivate();
        waitFor([&] { return window->isActive(); }, "Hello window did not regain focus");
        frame();
    };
    results.clear();
    click(window, "helloSignInOptions");
    switchAwayAndBack();
    const bool needsSetup = waitForCheck();
    require(results.isEmpty() && hello->property("opened").toBool(), "Hello rechecked twice or closed on return");
    // 已配置的机器也要覆盖用户取消设置后仍能手动重试，且普通切窗不会再次预检。
    if (!needsSetup)
        vault.helloSetupFinished(QStringLiteral("请先在登录选项中设置 Windows Hello。"), true);
    results.clear();
    switchAwayAndBack();
    require(results.isEmpty() && hello->property("phase").toString() == "unavailable",
            "normal focus change retriggered Hello setup");
    click(window, "helloRetry");
    // 在新的检查结束前撤销真实请求，只给当前弹窗投递策略限制。随后重试须收到一次新的真实结果。
    vault.cancelHelloSetup();
    vault.helloSetupFinished(QStringLiteral("系统策略已禁用 Windows Hello。"), false);
    frame();
    require(!item(window->contentItem(), "helloSignInOptions") && !item(window->contentItem(), "helloPassword"),
            "policy-disabled Hello displayed setup or credential controls");
    results.clear();
    click(window, "helloRetry");
    waitForCheck();
    vault.helloSetupFinished({}, false);
    frame();
    openedDialog(window, "helloPrompt");
    auto *password = visibleItem(window, "helloPassword");
    auto *enable = visibleItem(window, "helloEnable");
    require(!enable->isEnabled(), "Hello accepted an empty password");
    password->setProperty("text", "incorrect");
    results.clear();
    click(window, "helloEnable");
    require(!enable->isEnabled() && !password->isEnabled() && password->property("text").toString().isEmpty()
            && !vault.busy(), "Hello submission retained the password or disabled the whole page");
    waitFor([&] { return !results.isEmpty(); }, "Hello password check did not finish");
    require(hello->property("opened").toBool() && !vault.hello() && vault.error().isEmpty()
            && visibleItem(window, "helloStatus")->property("text").toString().contains("主密码不正确")
            && password->isEnabled(), "wrong password closed Hello or hid the inline retry");
    frame();
    if (!previews.isEmpty())
        require(window->grabWindow().save(previews + "/hello-password.png"), "Hello retry preview failed");
    password->setProperty("text", "discard-test-input");
    dismiss(window, hello, true);
    results.clear();
    click(window, "helloSettings");
    hello = dialogWithHeader(window, "helloPrompt");
    waitForCheck();
    vault.helloSetupFinished({}, false);
    require(!vault.hello() && visibleItem(window, "helloPassword")->property("text").toString().isEmpty(),
            "dismissed Hello prompt retained a credential or enabled Hello");
    dismiss(window, hello);
}

// 用不可执行的占位文件模拟已安装的 Chrome。直连若尝试启动浏览器或导航扩展地址，会报错且无法进入等待页。
static void checkChromeDirect(QQuickWindow *window, Session &vault) {
    QTemporaryDir temp;
    require(temp.isValid(), "browser fixture unavailable");
    const auto program = pb::Path(temp.path().toStdWString()) / L"chrome.exe";
    pb::writeAtomic(program, pb::Bytes{'Q', 'A'});
    browser_tests::TestRegistry registry;
    registry.mapCurrentUser();
    const auto &chrome = pb::browserTargets[pb::browserIndex("chrome")];
    registry.registerApp(chrome, program);
    require(pb::browserExecutable(chrome) == program, "browser test selected real Chrome");
    vault.attach(window, reinterpret_cast<HWND>(window->winId()));
    vault.browserChanged();
    require(visibleItem(window, "connectBrowser1")->isEnabled(), "missing icon disabled installed Chrome");
    click(window, "connectBrowser1");
    auto *guide = openedDialog(window, "browserGuide", 2);
    click(window, "browserDirect");
    require(guide->property("step") == QStringLiteral("direct") && guide->property("path").toString().isEmpty()
            && vault.error().isEmpty(), "Chrome direct connection opened a private URL or failed");
    dismiss(window, guide);
}

void exerciseConnectionDialogs(QQuickWindow *window, Session &vault) {
    const auto location = vault.location();
    for (const auto button : {"backupVault", "restoreFileVault", "recoveryVault"}) {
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
        for (const auto step : {"start", "load", "wait", "direct", "resume", "paired", "done", "expired"}) {
            vault.guideStep(browser, step, QStringLiteral("test-extension"));
            const auto state = QString::fromLatin1(step);
            const int actions = state == "done" || state == "paired" ? 0 : state == "expired" ? 1 : 2;
            auto *guide = openedDialog(window, "browserGuide", actions);
            require(guide->property("step").toString() == step, "browser wizard displayed wrong step");
            // 未记录配置时要指明扩展内的操作，只有已记录的配置才能等待自动同步。
            if (state == "direct" || state == "resume" || state == "wait") {
                const auto hint = visibleItem(window, "browserGuideHint")->property("text").toString();
                require(hint.contains("本机配对") && hint.contains("同步收藏夹")
                        && hint.contains("自动同步") == (state == "resume")
                        && !item(window->contentItem(), "browserDirect") && item(window->contentItem(), "openBrowser"),
                        "browser guide did not explain how to finish pairing");
            }
            dismiss(window, guide, browser == 2);
        }
    }
    checkChromeDirect(window, vault);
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
            checked = button && button->property("text") == QStringLiteral("确认")
                      && showsDialogAction(button) && showsDialogHeader(dialog->contentItem(), dialog->title())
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

namespace {
// 从真实窗口消息检查第一次显示。记录子控件是否已绘制、是否仍被合成器隐藏，以及显示后有没有再次跳位。
struct PickerFrame {
    HWND dialog{};
    HWND owner{};
    RECT initial{};
    RECT shifted{};
    UINT_PTR timer{};
    bool painted{}, ready{}, moved{}, settled{}, closed{};
    bool replay{}, replayed{}, movable{};
};
thread_local PickerFrame frame;

bool presented(HWND window) {
    DWORD state{};
    return IsWindowVisible(window) && !IsIconic(window) &&
           (FAILED(DwmGetWindowAttribute(window, DWMWA_CLOAKED, &state, sizeof(state))) || !(state & DWM_CLOAKED_APP));
}

// 重放首帧返回后才入队的旧坐标。只给本次测试选择器发消息，不能把普通的 WM_NULL 当成排版完成。
constexpr UINT moveFlags = SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE;
LRESULT CALLBACK replayPlacement(HWND dialog, UINT message, WPARAM w, LPARAM l, UINT_PTR id, DWORD_PTR) {
    if (message == WM_NULL && w == id) {
        RemoveWindowSubclass(dialog, replayPlacement, id);
        frame.replayed = SetWindowPos(dialog, nullptr, frame.initial.left + 24, frame.initial.top + 16, 0, 0, moveFlags);
        return 0;
    }
    if (message == WM_NCDESTROY)
        RemoveWindowSubclass(dialog, replayPlacement, id);
    return DefSubclassProc(dialog, message, w, l);
}

// 首次绘制后仍观察一段时间。排版保护必须已经退出，后续正常移动不能被吸回原位。
void CALLBACK settlePicker(HWND, UINT, UINT_PTR timer, DWORD) {
    KillTimer(nullptr, timer);
    frame.timer = 0;
    const auto dialog = frame.dialog;
    RECT bounds{};
    frame.settled = presented(dialog) && GetWindowRect(dialog, &bounds) && EqualRect(&frame.initial, &bounds);
    if (frame.settled && frame.replay) {
        const auto &start = frame.initial;
        frame.movable = SetWindowPos(dialog, nullptr, start.left + 8, start.top + 8, 0, 0, moveFlags)
                        && GetWindowRect(dialog, &bounds) && bounds.left == start.left + 8 && bounds.top == start.top + 8;
        SetWindowPos(dialog, nullptr, start.left, start.top, 0, 0, moveFlags);
    }
    frame.closed = PostMessageW(dialog, WM_CLOSE, 0, 0);
}

LRESULT CALLBACK observePicker(int code, WPARAM w, LPARAM l) {
    if (code == HC_ACTION) {
        const auto &msg = *reinterpret_cast<const CWPRETSTRUCT *>(l);
        if (msg.message == WM_SHOWWINDOW && msg.wParam && !frame.dialog &&
            GetClassLongW(msg.hwnd, GCW_ATOM) == 0x8002 && !(GetWindowLongW(msg.hwnd, GWL_STYLE) & WS_CHILD)) {
            frame.dialog = msg.hwnd;
            frame.owner = GetWindow(msg.hwnd, GW_OWNER);
            GetWindowRect(msg.hwnd, &frame.initial);
            if (frame.replay) {
                SendMessageW(msg.hwnd, WM_NULL, 0, 0);
                SetWindowPos(msg.hwnd, nullptr, frame.initial.left + 32, frame.initial.top + 24, 0, 0, moveFlags);
            }
            frame.timer = SetTimer(nullptr, 0, 160, settlePicker);
            if (!frame.timer)
                PostMessageW(msg.hwnd, WM_CLOSE, 0, 0);
        } else if (msg.message == WM_PAINT && frame.dialog && IsChild(frame.dialog, msg.hwnd)) {
            frame.painted = true;
        } else if (msg.message == WM_WINDOWPOSCHANGED && msg.hwnd == frame.dialog &&
                   !frame.settled && IsWindowVisible(msg.hwnd)) {
            RECT current{};
            GetWindowRect(msg.hwnd, &current);
            if (!frame.moved && !EqualRect(&frame.initial, &current)) {
                frame.moved = true;
                frame.shifted = current;
            }
            if (reinterpret_cast<const WINDOWPOS *>(msg.lParam)->flags & SWP_SHOWWINDOW) {
                frame.ready = frame.painted && presented(msg.hwnd) && presented(frame.owner);
                const auto id = reinterpret_cast<UINT_PTR>(&frame);
                if (frame.replay && SetWindowSubclass(msg.hwnd, replayPlacement, id, 0))
                    PostMessageW(msg.hwnd, WM_NULL, id, 0);
            }
        }
    }
    return CallNextHookEx(nullptr, code, w, l);
}

// 允许系统外框取整和在工作区边缘贴边，不能沿用上一次在别处打开的坐标。
bool centered(HWND owner, const RECT &bounds) {
    RECT parent{};
    MONITORINFO screen{sizeof(screen)};
    if (!GetWindowRect(owner, &parent) || !GetMonitorInfoW(MonitorFromWindow(owner, MONITOR_DEFAULTTONEAREST), &screen))
        return false;
    const auto &work = screen.rcWork;
    auto aligned = [](LONG a, LONG b, LONG centerSum, LONG low, LONG high) {
        if (b - a >= high - low)
            return a == low;
        if (a < low || b > high)
            return false;
        const auto delta = a + b - centerSum;
        return std::abs(delta) <= 1 || (delta > 0 && a == low) || (delta < 0 && b == high);
    };
    return aligned(bounds.left, bounds.right, parent.left + parent.right, work.left, work.right)
        && aligned(bounds.top, bounds.bottom, parent.top + parent.bottom, work.top, work.bottom);
}

void checkPicker(QWindow *owner, const std::function<QString()> &open, bool replay = false) {
    frame = {};
    frame.replay = replay;
    const HHOOK trace = SetWindowsHookExW(WH_CALLWNDPROCRET, observePicker, nullptr, GetCurrentThreadId());
    require(trace, "native picker observer unavailable");
    const auto cleanup = qScopeGuard([&] {
        if (frame.timer) KillTimer(nullptr, frame.timer);
        UnhookWindowsHookEx(trace);
    });
    const auto path = open();
    require(frame.closed && path.isEmpty(), "closing a system picker returned a path");
    require(frame.owner == reinterpret_cast<HWND>(owner->winId()), "native picker opened without its owner");
    require(frame.painted, "native picker did not paint its children");
    require(frame.ready, "native picker showed before painting or stayed hidden");
    require(!frame.moved, qPrintable(QString("native picker moved from (%1,%2) to (%3,%4)")
            .arg(frame.initial.left).arg(frame.initial.top).arg(frame.shifted.left).arg(frame.shifted.top)));
    require(frame.settled, "native picker did not retain its first visible bounds");
    require(!replay || (frame.replayed && frame.movable), "late placement not exercised or normal move blocked");
    require(centered(frame.owner, frame.initial), "native picker did not follow owner to its work area");
}

// 只在合成密钥窗口截取预览，模拟剪贴板的返回值，不改写用户剪贴板。
void checkRecoveryLayout(RecoveryView &view, const QString &previews) {
    const auto rect = [&](const QString &name) {
        auto *control = visibleItem(&view, name);
        return control->mapRectToScene(QRectF(QPointF{}, control->size()));
    };
    auto *copy = visibleItem(&view, "copyRecoveryKey");
    auto *error = visibleItem(&view, "recoveryError");
    const auto panel = rect("recoveryKeyPanel");
    const auto key = rect("recoveryKeyText");
    const auto icon = rect("copyRecoveryKey");
    const auto save = rect("saveRecoveryKey");
    require(panel.contains(icon) && panel.contains(key) && icon.left() >= key.right() + 6
            && qAbs(icon.center().y() - key.center().y()) <= 1 && save.top() >= panel.bottom() + 16
            && view.height() - save.bottom() >= 22, "recovery copy or save action misplaced");
    if (!previews.isEmpty())
        require(view.grabWindow().save(previews + "/recovery.png"), "recovery preview failed");
    const auto feedback = [&](bool ok) {
        require(QMetaObject::invokeMethod(copy, "showCopyResult", Q_ARG(QVariant, QVariant(ok))),
                "missing copy feedback");
        require(error->property("text").toString().isEmpty() == ok
                && copy->property("glyph") == QString(QChar(ok ? 0xE73E : 0xE8C8))
                && rect("saveRecoveryKey") == save, "incorrect copy result or moving save button");
    };
    feedback(true);
    if (!previews.isEmpty())
        require(view.grabWindow().save(previews + "/recovery-copied.png"), "copy preview failed");
    feedback(false);
    feedback(true);
    waitFor([&] { return copy->property("glyph") == QString(QChar(0xE8C8)); }, "copy checkmark stayed on screen");
}

// 只在隔离桌面中操作测试宿主的文件名输入框，读回内容一致后才能确认。
bool submitFilename(HWND dialog, const std::wstring &filename) {
    HWND field{};
    EnumChildWindows(dialog, [](HWND child, LPARAM data) -> BOOL {
        wchar_t name[32]{};
        GetClassNameW(child, name, std::size(name));
        const int id = GetDlgCtrlID(child);
        // Qt 的原生打开框和恢复密钥的系统保存框使用不同的文件名控件编号。
        if ((id != 1001 && id != 1148 && id != 1152) || _wcsicmp(name, L"Edit") || !IsWindowVisible(child))
            return TRUE;
        *reinterpret_cast<HWND *>(data) = child;
        return FALSE;
    }, reinterpret_cast<LPARAM>(&field));
    wchar_t text[1024]{};
    return field && SetWindowTextW(field, filename.c_str()) && GetWindowTextW(field, text, std::size(text))
            && text == filename && PostMessageW(dialog, WM_COMMAND, IDOK, 0);
}

// 只输入相对文件名，验证 Shell 实际进入指定目录，不能用绝对路径绕过初始目录错误。
void checkVaultDirectory(UiTools &ui, const QString &directory) {
    const QString name = "picker-test.gsync";
    QFile sample(QDir(directory).filePath(name));
    require(sample.open(QIODevice::WriteOnly | QIODevice::NewOnly), "temporary vault selection fixture failed");
    sample.close();
    static thread_local HWND owner;
    static thread_local bool submitted;
    owner = reinterpret_cast<HWND>(ui.owner->winId());
    submitted = false;
    const auto timer = SetTimer(nullptr, 0, 200, [](HWND, UINT, UINT_PTR, DWORD) {
        const HWND dialog = GetWindow(owner, GW_ENABLEDPOPUP);
        if (!dialog || GetWindow(dialog, GW_OWNER) != owner || !presented(dialog))
            return;
        // 目录错误时 Windows 会弹出找不到文件提示。只取消本次测试选择器及其提示。
        const HWND message = GetWindow(dialog, GW_ENABLEDPOPUP);
        if (message && GetWindow(message, GW_OWNER) == dialog)
            PostMessageW(message, WM_CLOSE, 0, 0);
        else if (!submitted && submitFilename(dialog, L"picker-test.gsync"))
            submitted = true;
        else
            PostMessageW(dialog, WM_CLOSE, 0, 0);
    });
    require(timer, "cannot observe native vault picker");
    const auto cleanup = qScopeGuard([&] { KillTimer(nullptr, timer); });
    const auto selected = ui.chooseVault(false, QStringLiteral("打开保险库"), directory);
    require(submitted, "cannot enter the relative vault filename");
    require(QFileInfo(selected) == QFileInfo(sample), "native picker ignored the given vault directory");
}

// 原生模态循环由 Windows 派发消息。仅处理本测试窗口直接拥有的弹窗，只有读回临时路径才允许提交。
void checkRecoverySave(RecoveryView &view, const QString &path, bool success) {
    struct SaveProbe {
        HWND owner;
        std::wstring filename;
        bool submitted{}, confirmed{};
    };
    static thread_local SaveProbe probe;
    probe = {reinterpret_cast<HWND>(view.winId()), QDir::toNativeSeparators(path).toStdWString()};
    const auto timer = SetTimer(nullptr, 0, 100, [](HWND, UINT, UINT_PTR, DWORD) {
        const HWND dialog = GetWindow(probe.owner, GW_ENABLEDPOPUP);
        if (!dialog || GetWindow(dialog, GW_OWNER) != probe.owner || !presented(dialog))
            return;
        wchar_t title[128]{};
        GetWindowTextW(dialog, title, std::size(title));
        if (!probe.submitted && !wcscmp(title, L"保存恢复密钥")) {
            probe.submitted = submitFilename(dialog, probe.filename);
            if (probe.submitted)
                return;
        } else if (probe.submitted && !wcscmp(title, L"Gsync")) {
            // MB_OK 的唯一按钮在部分 Windows 版本使用控件编号 2，点击实际按钮才能验证完整确认流程。
            const HWND ok = FindWindowExW(dialog, nullptr, L"Button", nullptr);
            if (ok && !FindWindowExW(dialog, ok, L"Button", nullptr)) {
                probe.confirmed = IsWindowVisible(probe.owner) && !IsWindowEnabled(probe.owner)
                                  && GetFileAttributesW(probe.filename.c_str()) != INVALID_FILE_ATTRIBUTES;
                PostMessageW(ok, BM_CLICK, 0, 0);
                return;
            }
        }
        PostMessageW(dialog, WM_CLOSE, 0, 0);
    });
    require(timer, "cannot watch native recovery save dialogs");
    const auto cleanup = qScopeGuard([&] { KillTimer(nullptr, timer); });
    click(&view, "saveRecoveryKey");
    require(probe.submitted, "could not submit temporary path to recovery picker");
    require(probe.confirmed == success, success ? "missing recovery confirmation" : "unexpected recovery confirmation");
    require(view.isVisible() != success && QFile::exists(path) == success, "recovery save or dismissal failed");
    if (!success)
        require(!visibleItem(&view, "recoveryError")->property("text").toString().isEmpty(),
                "missing recovery export failure");
}
}

void exerciseFilePickers(QQuickWindow *window, const QString &previews) {
    UiTools ui;
    QTemporaryDir folder;
    require(folder.isValid() && QDir(folder.path()).mkdir("选择目录"), "missing picker test folder");
    const auto title = QStringLiteral("打开保险库");
    require(ui.chooseVault(false, title, folder.path()).isEmpty(), "missing owner must cancel the picker");
    ui.owner = window;
    checkPicker(window, [&] { return ui.chooseVault(false, title, folder.path()); });
    const auto origin = window->position();
    window->setPosition(window->screen()->availableGeometry().topLeft() + QPoint(2, 2));
    checkPicker(window, [&] { return ui.chooseVault(false, title, folder.path()); }, true);
    checkPicker(window, [&] { return ui.chooseVault(true, QStringLiteral("新建保险库"), folder.path()); });
    checkVaultDirectory(ui, folder.filePath("选择目录"));
    checkPicker(window, [&] { return ui.chooseFile(false, QStringLiteral("添加附件"), "*"); });
    checkPicker(window, [&] { return ui.chooseFile(true, QStringLiteral("下载附件"), "*", "sample.txt"); });
    checkPicker(window, [&] { return ui.chooseFolder({}); });
    // 有副屏时也覆盖负坐标和工作区右下边界，恢复后再由独立密钥窗口打开保存框。
    const auto *originalScreen = window->screen();
    for (auto *screen : QGuiApplication::screens()) {
        if (screen == originalScreen)
            continue;
        const auto corner = screen->availableGeometry().bottomRight();
        window->setPosition(corner - QPoint(window->width(), window->height()));
        waitFor([&] { return window->screen() == screen; }, "owner did not reach the other screen");
        checkPicker(window, [&] { return ui.chooseVault(false, title, folder.path()); });
    }
    window->setPosition(origin);
    // 恢复密钥导出由独立窗口调用 Win32 保存框。只用合成数据，取消后不能导出或关闭受保护的父窗。
    const std::wstring key = L"TESTonly1234TESTonly5678TESTonly9012TESTabc=";
    RecoveryView recovery(window, {L"测试", L"sample.gsync", false}, key);
    showDialogWindow(recovery);
    waitFor([&] { return recovery.isExposed(); }, "recovery dialog not exposed");
    RECT bounds{};
    require(GetWindowRect(reinterpret_cast<HWND>(recovery.winId()), &bounds)
            && centered(reinterpret_cast<HWND>(window->winId()), bounds), "recovery dialog misplaced");
    checkRecoveryLayout(recovery, previews);
    checkPicker(&recovery, [&] { return recovery.saveKey(); });
    require(recovery.isVisible(), "cancelling file selection dismissed the recovery dialog");
    QTemporaryDir output;
    require(output.isValid(), "missing temporary recovery export folder");
    checkRecoverySave(recovery, output.filePath("invalid.dat"), false);
    QFile saved(output.filePath("sample.txt"));
    checkRecoverySave(recovery, saved.fileName(), true);
    require(window->isVisible() && saved.open(QIODevice::ReadOnly)
            && saved.readAll().contains(QString::fromStdWString(key).toUtf8()), "wrong recovery export or parent closed");
}

void exerciseServicePicker(QQuickWindow *window, const QString &directory) {
    UiTools ui;
    ui.owner = window;
    checkPicker(window, [&] { return ui.chooseFolder(directory); });
}
}
