// 在临时配置和真正的 Qt Quick 窗口中验证业务入口，生成的预览和密钥均为测试数据。
#include <winsock2.h>
#include "session.hpp"
#include "service.hpp"
#include "ui_tools.hpp"
#include "sql_vault.hpp"
#include "remote_vault.hpp"
#include <QApplication>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickWindow>
#include <QQuickItem>
#include <QTcpServer>
#include <QTest>
#include <QTemporaryDir>
#include <QFile>
#include <QDialog>
#include <QTimer>

namespace {
void require(bool ok, const char *message) {
    if (!ok)
        throw std::runtime_error(message);
}
void waitFor(const std::function<bool()> &check, const char *message) {
    require(QTest::qWaitFor(check, 15000), message);
}
QQuickItem *item(QQuickItem *root, const QString &name) {
    if (root->objectName() == name && root->isVisible())
        return root;
    for (auto *child : root->childItems())
        if (auto result = item(child, name))
            return result;
    return nullptr;
}
QQuickItem *visibleItem(QQuickWindow *w, const QString &name) {
    QQuickItem *result{};
    waitFor(
        [&] {
            result = item(w->contentItem(), name);
            return result != nullptr;
        },
        qPrintable(name));
    return result;
}
void click(QQuickWindow *w, const QString &name) {
    auto control = visibleItem(w, name);
    QTest::mouseClick(w, Qt::LeftButton, {}, control->mapToScene(control->boundingRect().center()).toPoint());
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
    engine.load(QUrl("qrc:/qml/" + file));
    require(!engine.rootObjects().isEmpty(), "QML root did not load");
    auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
    waitFor([&] { return window && window->isExposed(); }, "window was not exposed");
    return window;
}
void capture(QQuickWindow *window, const QString &path) {
    if (path.isEmpty())
        return;
    QTest::qWait(150);
    require(window->grabWindow().save(path), "could not capture rendered window");
}
} // namespace
int main(int argc, char **argv) {
    QApplication app(argc, argv);
    UiTools::configure(app);
    QTemporaryDir tmp;
    try {
        require(tmp.isValid(), "temporary profile unavailable");
        const auto root = pb::Path(tmp.path().toStdWString());
        const auto file = root / L"原生测试.pbsync";
        auto seed = pb::SqlVault::create(file, "example-only");
        pb::Entry entry;
        entry.kind = "login";
        entry.title = "团队邮箱";
        entry.username = "design@example.test";
        entry.url = "https://mail.example.test";
        entry.password = "example-only";
        entry.notes = "用于接收项目通知。";
        auto old = pb::Vault::view(seed, root, false);
        auto id = old->save(entry);
        old.reset();
        seed.reset();
        auto where = QString::fromStdWString(file.wstring()).toUtf8();
        pb::writeAtomic(root / L"last-location", pb::Bytes(where.begin(), where.end()));
        Session vault(root);
        UiTools ui;
        QQmlApplicationEngine client;
        client.rootContext()->setContextProperty("vault", &vault);
        client.rootContext()->setContextProperty("systemUi", &ui);
        auto window = load(client, "Client.qml");
        ui.owner = window;
        auto directory = argc > 1 ? QString::fromLocal8Bit(argv[1]) : QString{};
        auto shot = [&](QQuickWindow *w, QString name) {
            if (!directory.isEmpty())
                capture(w, directory + "/" + name + ".png");
        };
        shot(window, "unlock");
        click(window, "homeGenerator");
        auto slider = visibleItem(window, "lengthSlider");
        auto from = slider->mapToScene(QPointF(slider->width() * 0.3, slider->height() / 2)).toPoint();
        auto to = slider->mapToScene(QPointF(slider->width() * 0.9, slider->height() / 2)).toPoint();
        QTest::mousePress(window, Qt::LeftButton, {}, from);
        QTest::mouseMove(window, to);
        QTest::mouseRelease(window, Qt::LeftButton, {}, to);
        require(slider->property("value").toInt() > 40, "slider length did not follow drag");
        require(visibleItem(window, "generatorPreview")->property("text").toString().size() ==
                    slider->property("value").toInt(),
                "preview length differs from slider");
        shot(window, "generator");
        QTest::keyClick(window, Qt::Key_Escape);
        waitFor([&] { return !item(window->contentItem(), "lengthSlider"); }, "generator did not close on Escape");
        exercisePassword(window, "unlockPassword", true);
        click(window, "homeCreate");
        exercisePassword(window, "createPassword");
        exercisePassword(window, "createConfirm");
        click(window, "formBack");
        click(window, "homeConnect");
        exercisePassword(window, "davPassword");
        click(window, "formBack");
        // 系统锁定即使发生在解锁页也必须清空旧凭据。
        visibleItem(window, "unlockPassword")->setProperty("text", "pending-input");
        vault.lock();
        auto field = visibleItem(window, "unlockPassword");
        require(field->property("text").toString().isEmpty(), "lock retained unsubmitted password");
        field->setProperty("text", "incorrect");
        click(window, "unlockSubmit");
        waitFor([&] { return !vault.busy() && !vault.error().isEmpty(); }, "incorrect secret not rejected");
        field->setProperty("text", "example-only");
        click(window, "unlockSubmit");
        waitFor([&] { return vault.opened(); }, "native vault did not unlock");
        click(window, "nav1");
        require(vault.detail(false, QString::fromStdString(id))["username"] == "design@example.test",
                "native entry lost");
        shot(window, "passwords");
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
        require(vault.save({{"kind", "folder"}, {"title", "Qt bookmarks"}}), "folder not created");
        auto top = vault.directory("", {});
        require(!top.value("rows").toList().isEmpty(), "bookmark directory not loaded");
        auto node = vault.entries(true, false, "", "Qt bookmarks").first().toMap();
        require(vault.save({{"kind", "bookmark"},
                            {"parent", node["id"]},
                            {"title", "示例"},
                            {"url", "https://example.test/"}}),
                "bookmark save failed");
        auto child = vault.directory(node["id"].toString(), {}).value("rows").toList();
        require(child.size() == 1 && !vault.bookmarkPages().isEmpty(), "nested bookmark or web tools missing");
        auto childId = child.first().toMap()["id"].toString();
        vault.itemAction(true, childId, "remove");
        require(vault.entries(true, true, "", "").size() == 1, "bookmark not recycled");
        vault.itemAction(true, childId, "recover");
        vault.exportBookmarks("", "check", {"https://unlisted.example.test/"});
        waitFor([&] { return !vault.busy(); }, "invalid export did not finish");
        require(!vault.error().isEmpty() && vault.exportProgress() < 0, "export accepted an unlisted URL");
        vault.clearError();
        click(window, "nav2");
        shot(window, "connections");
        auto backup = QString::fromStdWString((root / L"backup.pbsync").wstring());
        vault.backup(backup, "backup-only", false);
        waitFor([&] { return !vault.busy(); }, "backup did not finish");
        auto restored = pb::SqlVault::unlock(backup.toStdWString(), "backup-only");
        require(pb::Vault::view(restored, root, false)->entries().size() == 2, "backup contents differ");
        vault.lock();
        require(!vault.opened() && vault.detail(false, QString::fromStdString(id)).isEmpty(),
                "lock retained sensitive entry");
        // 创建路径与口令错误均须显式失败；创建成功后关闭仅属于本测试的恢复密钥窗口。
        QTimer closeRecovery;
        QObject::connect(&closeRecovery, &QTimer::timeout, [] {
            if (auto *d = QGuiApplication::modalWindow(); d && d->title() == QStringLiteral("保存恢复密钥"))
                d->close();
        });
        closeRecovery.start(40);
        vault.openLocal(QString::fromStdWString((root / L"created.pbsync").wstring()), "created-only", true);
        waitFor([&] { return vault.opened() && !vault.busy(); }, "new vault not created");
        vault.lock();
        // 以真实 HTTP.sys 服务检查相对/完整 URL、目录更新、服务器认证和远端新建后再次解锁。
        DavService server(root);
        QQmlApplicationEngine serviceUi;
        serviceUi.rootContext()->setContextProperty("service", &server);
        serviceUi.rootContext()->setContextProperty("systemUi", &ui);
        serviceUi.rootContext()->setContextProperty("trayAvailable", false);
        auto davWindow = load(serviceUi, "WebDav.qml");
        require(server.directory("work", true) && !server.directory("WORK", true), "duplicate directory accepted");
        require(server.routes().last().toMap()["url"] == "/dav/work/", "wrong stopped URL");
        QTcpServer port;
        require(port.listen(QHostAddress::LocalHost, 0), "no test port");
        auto number = port.serverPort();
        port.close();
        exercisePassword(davWindow, "servicePassword");
        auto addressBox = visibleItem(davWindow, "listenAddress");
        int loopback = server.addresses(false).indexOf("127.0.0.1");
        require(loopback >= 0, "loopback address missing");
        click(davWindow, "listenAddress");
        QTest::keyClick(davWindow, Qt::Key_Escape);
        addressBox->setProperty("currentIndex", loopback);
        require(addressBox->property("currentText").toString() == "127.0.0.1",
                "loopback selection did not reach the combo box");
        visibleItem(davWindow, "listenPort")->setProperty("text", QString::number(number));
        visibleItem(davWindow, "serviceUser")->setProperty("text", "test-user");
        visibleItem(davWindow, "servicePassword")->setProperty("text", "test-server");
        click(davWindow, "toggleService");
        require(server.running(), qPrintable(server.error()));
        const QString address = server.routes().last().toMap()["url"].toString();
        require(address.startsWith("http://127.0.0.1:"), "server URL is not reachable");
        shot(davWindow, "webdav");
        vault.inspect(address, "test-user", "wrong");
        waitFor([&] { return !vault.busy(); }, "auth timeout");
        require(!vault.error().isEmpty(), "wrong server password accepted");
        bool exists = true;
        QObject::connect(&vault, &Session::connected, [&](bool found, const QString &) { exists = found; });
        vault.inspect(address, "test-user", "test-server");
        waitFor([&] { return !vault.busy(); }, "probe timeout");
        require(!exists && vault.error().isEmpty(), "new directory not empty");
        vault.openRemote("remote-only", true);
        waitFor([&] { return vault.opened() && !vault.busy(); }, "remote create failed");
        vault.lock();
        vault.inspect(address, "test-user", "test-server");
        waitFor([&] { return !vault.busy(); }, "probe timeout");
        require(exists, "remote manifest missing");
        vault.openRemote("remote-only", false);
        waitFor([&] { return vault.opened() && !vault.busy(); }, "remote unlock failed");
        vault.lock();
        click(davWindow, "toggleService");
        waitFor([&] { return !server.running(); }, "server did not stop");
        require(server.directory("work", false), "remove route failed");
        puts("Qt Fluent vault, generator, editor, backup, WebDAV and lock checks passed");
        return 0;
    } catch (const std::exception &e) {
        fprintf(stderr, "Qt check failed: %s\n", e.what());
        return 1;
    }
}
