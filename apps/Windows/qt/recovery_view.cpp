// 密钥缓冲由调用方持有至模态循环退出。普通输入或点眼睛始终不会更改主窗的捕获属性。
#include "recovery_view.hpp"
#include "dialog_window.hpp"
#include "picker_presentation.hpp"
#include "private_clipboard.hpp"
#include <QQmlContext>
#include <QEventLoop>

RecoveryView::RecoveryView(QWindow *owner, pb::ui::RecoveryKeySource source, const std::wstring &key)
    : source_(std::move(source)), key_(key) {
    configureDialogWindow(*this, owner, tr("保存恢复密钥"));
    SetWindowDisplayAffinity(reinterpret_cast<HWND>(winId()), WDA_EXCLUDEFROMCAPTURE);
    rootContext()->setContextProperty("recoveryView", this);
    setSource(QUrl("qrc:/qml/Recovery.qml"));
    // 由内容和底部留白决定窗口尺寸，固定高度会在字体变大时挤掉按钮下边距。
    setMinimumSize(size());
    setMaximumSize(size());
}
QString RecoveryView::secret() const { return revoked_ ? QString{} : QString::fromStdWString(key_); }
void RecoveryView::revoke() {
    revoked_ = true;
    // 保存和确认均会进入系统模态循环。锁定时只取消本窗口拥有的弹窗，避免残留在锁屏页。
    const auto owner = reinterpret_cast<HWND>(winId());
    const auto popup = GetWindow(owner, GW_ENABLEDPOPUP);
    if (popup && GetWindow(popup, GW_OWNER) == owner)
        PostMessageW(popup, WM_CLOSE, 0, 0);
    hide();
}
void RecoveryView::present() {
    if (status() != QQuickView::Ready)
        throw pb::Fault("无法显示恢复密钥窗口");
    QEventLoop loop;
    connect(this, &QWindow::visibleChanged, &loop, [&](bool visible) {
        if (!visible)
            loop.quit();
    });
    showDialogWindow(*this);
    if (isVisible())
        loop.exec();
}
bool RecoveryView::copyKey() {
    return !revoked_ && pb::ui::copyPrivateText(reinterpret_cast<HWND>(winId()), key_);
}
QString RecoveryView::saveKey() {
    if (revoked_)
        return {};
    try {
        const auto owner = reinterpret_cast<HWND>(winId());
        std::optional<pb::ui::RecoveryFileResult> result;
        {
            PickerPresentation presentation(owner);
            result = pb::ui::saveRecoveryKey(owner, source_, key_, revoked_);
        }
        if (!result || revoked_)
            return {};
        if (!result->saved)
            return QString::fromWCharArray(result->message);
        // 写入成功才弹出确认，系统消息框不包含密钥或文件路径。确认仅关闭当前恢复窗口。
        const int answer = MessageBoxW(owner, L"恢复密钥已保存到文件。", L"Gsync", MB_OK | MB_ICONINFORMATION);
        if (!answer && !revoked_)
            return tr("文件已保存，无法显示确认窗口。");
        if (!revoked_ && answer == IDOK)
            close();
        return {};
    } catch (const std::exception &e) {
        return QString::fromUtf8(e.what());
    }
}
