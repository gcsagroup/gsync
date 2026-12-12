// 服务端与客户端独立持锁；托盘关闭窗口保留监听，显式退出或销毁时等待 HTTP.sys 请求结束。
#include "service.hpp"
#include "ui_tools.hpp"
#include "native_host.hpp"
#include <QApplication>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QMenu>
#include <QSystemTrayIcon>
#include <QClipboard>

int main(int argc, char **argv) {
    bool fixture = argc == 2 && std::string_view(argv[1]) == "--fixture";
    NativeHost host;
    if (int result = host.acquire(true, !fixture); result != -1)
        return result;
    if (fixture)
        return pb::davhost::runFixture();
    QApplication app(argc, argv);
    app.setApplicationName("PB Sync WebDAV");
    app.setOrganizationName("GCSA");
    app.setWindowIcon(QIcon(":/PBsync.ico"));
    auto local = _wgetenv(L"LOCALAPPDATA");
    if (!local || !*local)
        return 1;
    UiTools::configure(app);
    DavService service(pb::Path(local) / L"PBsync");
    UiTools tools;
    QQmlApplicationEngine engine;
    const bool trayAvailable = QSystemTrayIcon::isSystemTrayAvailable();
    app.setQuitOnLastWindowClosed(!trayAvailable);
    engine.rootContext()->setContextProperty("service", &service);
    engine.rootContext()->setContextProperty("systemUi", &tools);
    engine.rootContext()->setContextProperty("trayAvailable", trayAvailable);
    engine.load(QUrl("qrc:/qml/WebDav.qml"));
    if (engine.rootObjects().isEmpty())
        return 1;
    auto window = qobject_cast<QWindow *>(engine.rootObjects().first());
    host.attach(window);
    tools.owner = window;
    QMenu menu;
    menu.addAction(QObject::tr("打开窗口"), [&] { host.activate(); });
    auto copy = menu.addAction(QObject::tr("复制默认连接地址"), [&] {
        if (service.running())
            QApplication::clipboard()->setText(service.routes().first().toMap()["url"].toString());
    });
    QObject::connect(&menu, &QMenu::aboutToShow,
                     [&] { copy->setEnabled(service.running() && !service.stopping()); });
    menu.addAction(QObject::tr("退出程序"), &app, &QApplication::quit);
    QSystemTrayIcon tray(app.windowIcon());
    tray.setContextMenu(&menu);
    tray.setToolTip(app.applicationName());
    QObject::connect(&tray, &QSystemTrayIcon::activated, [&](QSystemTrayIcon::ActivationReason reason) {
        if (reason == QSystemTrayIcon::Trigger || reason == QSystemTrayIcon::DoubleClick)
            host.activate();
    });
    if (trayAvailable)
        tray.show();
    return app.exec();
}
