// 服务端与客户端独立持锁；托盘关闭窗口保留监听，显式退出或销毁时等待 HTTP.sys 请求结束。
#include "service.hpp"
#include "service_tray.hpp"
#include "startup.hpp"
#include "ui_tools.hpp"
#include "native_host.hpp"
#include <QApplication>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QMenu>
#include <QClipboard>
#include <QTimer>

int main(int argc, char **argv) {
    const bool fixture = argc == 2 && std::string_view(argv[1]) == "--fixture";
    const bool fromLogin = Startup::requested(argc, argv);
    NativeHost host;
    if (int result = host.acquire(true, !fixture && !fromLogin); result != -1)
        return fromLogin && result == ERROR_ALREADY_EXISTS ? 0 : result;
    if (fixture)
        return pb::davhost::runFixture();
    QApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("Gsync 同步服务"));
    app.setOrganizationName("GCSA");
    UiTools::configure(app);
    const auto local = _wgetenv(L"LOCALAPPDATA");
    if (!local || !*local)
        return 1;
    DavService service(pb::clientProfile(local));
    UiTools tools;
    const bool trayAvailable = QSystemTrayIcon::isSystemTrayAvailable();
    Startup startup(Startup::Program::Server, fromLogin && trayAvailable);
    QQmlApplicationEngine engine;
    app.setQuitOnLastWindowClosed(!trayAvailable);
    engine.rootContext()->setContextProperty("startup", &startup);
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
    ServiceTray tray(service, *window, trayAvailable);
    tray.setContextMenu(&menu);
    QObject::connect(&tray, &QSystemTrayIcon::activated, [&](QSystemTrayIcon::ActivationReason reason) {
        if (reason == QSystemTrayIcon::Trigger || reason == QSystemTrayIcon::DoubleClick)
            host.activate();
    });
    if (trayAvailable)
        tray.show();
    // 登录时网卡可能晚于桌面就绪。只按本程序已登记的启动项恢复，用户打开窗口后立即交还控制权。
    QTimer retry;
    int attempts = 0;
    auto resume = [&] {
        if (!startup.enabled()) {
            retry.stop();
            return;
        }
        ++attempts;
        if (!service.resumeAtLogin() && attempts < 11 && !window->isVisible()) {
            retry.start(3000);
            return;
        }
        retry.stop();
        if (!service.running() && !window->isVisible())
            tray.showMessage(QObject::tr("同步服务未启动"), service.error(), QSystemTrayIcon::Warning);
    };
    if (fromLogin) {
        QObject::connect(&retry, &QTimer::timeout, resume);
        QObject::connect(window, &QWindow::visibleChanged, &retry, &QTimer::stop);
        QObject::connect(&tray, &QSystemTrayIcon::messageClicked, [&] { host.activate(); });
        resume();
    }
    return app.exec();
}
