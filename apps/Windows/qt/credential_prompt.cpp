// 浏览器消息桥同步等待选择。窗口只接收已规范化的来源和浏览器名称，不能读取保险库。
#include "credential_prompt.hpp"
#include "session.hpp"
#include <QEventLoop>
#include <QQuickItem>
#include <QQuickView>

bool askWebsiteAccess(const Session &session, QWindow *owner, const QString &browser, const QString &origin) {
    if (!owner || !session.opened())
        return false;
    QQuickView prompt;
    prompt.setFlags(Qt::Dialog | Qt::WindowTitleHint | Qt::WindowCloseButtonHint);
    prompt.setModality(Qt::ApplicationModal);
    prompt.setTransientParent(owner);
    prompt.setTitle(QObject::tr("授权网站凭据"));
    prompt.setInitialProperties({{"browser", browser}, {"origin", origin}});
    prompt.setSource(QUrl("qrc:/qml/CredentialPrompt.qml"));
    if (prompt.status() != QQuickView::Ready)
        return false;
    prompt.setMinimumSize(prompt.size());
    prompt.setMaximumSize(prompt.size());

    QEventLoop loop;
    QObject::connect(&session, &Session::locked, &prompt, &QWindow::close);
    QObject::connect(&prompt, &QWindow::visibleChanged, &loop, [&](bool visible) {
        if (!visible)
            loop.quit();
    });
    prompt.show();
    if (prompt.isVisible())
        loop.exec();
    // 只有用户激活允许按钮才设置结果；调用方随后仍核对原解锁代次。
    return session.opened() && prompt.rootObject()->property("approved").toBool();
}
