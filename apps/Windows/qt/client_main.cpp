// 桌面与本机消息宿主共用产品入口。浏览器宿主先分流，不创建 Qt 窗口或占用 GUI 实例锁。
#include "session.hpp"
#include "ui_tools.hpp"
#include "native_host.hpp"
#include "startup.hpp"
#include <QApplication>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QIcon>
#include <QMenu>
#include <QSystemTrayIcon>

int main(int argc, char **argv) {
    const wchar_t *local = _wgetenv(L"LOCALAPPDATA");
    if (!local || !*local)
        return 1;
    const auto root = pb::clientProfile(local);
    if (pb::isBrowserHost()) {
        try {
            return pb::runBrowserHost(root);
        } catch (...) {
            return 1;
        }
    }
    QApplication app(argc, argv);
    app.setApplicationName("Gsync");
    app.setOrganizationName("GCSA");
    app.setWindowIcon(QIcon(":/Gsync.ico"));
    NativeHost host;
    // 登录启动和手动启动一样显示客户端，已有托盘实例则直接恢复。
    if (int result = host.acquire(false, true); result != -1)
        return result;
    UiTools::configure(app);
    Session session(root);
    UiTools tools;
    const bool trayAvailable = QSystemTrayIcon::isSystemTrayAvailable();
    Startup startup(Startup::Program::Client, false);
    QQmlApplicationEngine engine;
    engine.rootContext()->setContextProperty("startup", &startup);
    engine.rootContext()->setContextProperty("trayAvailable", trayAvailable);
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
    // 仅在主窗收起期间显示托盘，手动再次启动或点击图标都恢复同一个锁定窗口。
    QMenu menu;
    QSystemTrayIcon tray(app.windowIcon());
    if (trayAvailable) {
        menu.addAction(QObject::tr("打开窗口"), [&] { host.activate(); });
        menu.addAction(QObject::tr("退出程序"), &app, &QApplication::quit);
        tray.setContextMenu(&menu);
        tray.setToolTip(app.applicationName());
        QObject::connect(&tray, &QSystemTrayIcon::activated, [&](QSystemTrayIcon::ActivationReason reason) {
            if (reason == QSystemTrayIcon::Trigger || reason == QSystemTrayIcon::DoubleClick)
                host.activate();
        });
        QObject::connect(window, &QWindow::visibleChanged, &tray, [&](bool visible) {
            tray.setVisible(!visible && startup.closeToTray());
        });
    }
    int result = app.exec();
    host.locked = {};
    host.browserRequest = {};
    return result;
}
