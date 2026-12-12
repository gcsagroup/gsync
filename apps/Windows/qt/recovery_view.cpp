// 密钥缓冲由调用方持有至模态循环退出。普通输入或点眼睛始终不会更改主窗的捕获属性。
#include "recovery_view.hpp"
#include "private_clipboard.hpp"
#include <QQmlContext>
#include <QEventLoop>

RecoveryView::RecoveryView(QWindow *owner, pb::ui::RecoveryKeySource source, const std::wstring &key)
    : source_(std::move(source)), key_(key) {
    setFlags(Qt::Dialog | Qt::WindowTitleHint | Qt::WindowCloseButtonHint);
    setModality(Qt::ApplicationModal);
    setTransientParent(owner);
    setTitle(tr("保存恢复密钥"));
    setResizeMode(QQuickView::SizeRootObjectToView);
    resize(540, 236);
    setMinimumSize(size());
    setMaximumSize(size());
    SetWindowDisplayAffinity(reinterpret_cast<HWND>(winId()), WDA_EXCLUDEFROMCAPTURE);
    rootContext()->setContextProperty("recoveryView", this);
    setSource(QUrl("qrc:/qml/Recovery.qml"));
}
QString RecoveryView::secret() const { return revoked_ ? QString{} : QString::fromStdWString(key_); }
void RecoveryView::revoke() {
    revoked_ = true;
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
    show();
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
        auto result = pb::ui::saveRecoveryKey(reinterpret_cast<HWND>(winId()), source_, key_, revoked_);
        return result && !revoked_ ? QString::fromWCharArray(result->message) : QString{};
    } catch (const std::exception &e) {
        return QString::fromUtf8(e.what());
    }
}
