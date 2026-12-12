// 桌面与本机消息宿主共用产品入口。浏览器宿主先分流，不创建 Qt 窗口或占用 GUI 实例锁。
#include "session.hpp"
#include "ui_tools.hpp"
#include "native_host.hpp"
#include <QApplication>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QIcon>

int main(int argc, char **argv) {
    const wchar_t *local = _wgetenv(L"LOCALAPPDATA");
    if (!local || !*local)
        return 1;
    const auto root = pb::Path(local) / L"PBsync";
    if (pb::isBrowserHost()) {
        try {
            return pb::runBrowserHost(root);
        } catch (...) {
            return 1;
        }
    }
    QApplication app(argc, argv);
    app.setApplicationName("PB Sync");
    app.setOrganizationName("GCSA");
    app.setWindowIcon(QIcon(":/PBsync.ico"));
    NativeHost host;
    if (int result = host.acquire(false, true); result != -1)
        return result;
    UiTools::configure(app);
    Session session(root);
    UiTools tools;
    QQmlApplicationEngine engine;
    engine.rootContext()->setContextProperty("vault", &session);
    engine.rootContext()->setContextProperty("systemUi", &tools);
    engine.load(QUrl("qrc:/qml/Client.qml"));
    if (engine.rootObjects().isEmpty())
        return 1;
    auto window = qobject_cast<QWindow *>(engine.rootObjects().first());
    host.attach(window);
    tools.owner = window;
    session.attach(window, host.receiver());
    host.locked = [&] { session.lock(); };
    host.browserRequest = [&] { session.receiveBrowser(); };
    int result = app.exec();
    host.locked = {};
    host.browserRequest = {};
    return result;
}
