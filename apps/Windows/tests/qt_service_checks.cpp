// 只用回环端口与临时应用配置，验收服务端重开和开机恢复，不修改当前用户的启动项。
#include "service.hpp"
#include "qt_dialog_checks.hpp"
#include "qt_ui_checks.hpp"
#include <QDir>
#include <QTcpServer>

namespace qtCheck {
void exerciseServiceProfiles(const QString &directory) {
    const pb::Path base(directory.toStdWString());
    const auto profile = base / L"profile";
    const auto first = base / L"服务 A", second = base / L"服务 B";
    const auto file = profile / L"webdav-server.dpapi";
    const auto text = [](const pb::Path &path) { return QString::fromStdWString(path.native()); };
    QTcpServer port;
    require(port.listen(QHostAddress::LocalHost, 0), "no test port for service startup");
    const int number = port.serverPort();
    port.close();
    const auto address = L"http://127.0.0.1:" + std::to_wstring(number) + L"/dav/";
    {
        DavService service(profile, first);
        require(service.resumeAtLogin() && !service.running() && !std::filesystem::exists(first),
                "unconfigured login created a directory or started a service");
        service.start(false, "127.0.0.1", number, "first-user", "first-secret");
        require(service.running() && service.error().isEmpty(), "first service did not save");
    }
    {
        DavService service(profile);
        require(!service.running() && service.root() == text(first) && service.saved().value("user") == "first-user"
                && !service.saved().contains("password"), "manual restart exposed a password or started the server");
        service.start(false, "127.0.0.1", number, "another-user", {});
        require(!service.running(), "another account reused saved password");
        service.selectRoot(text(second));
        service.start(false, "127.0.0.1", number, "first-user", {});
        require(!service.running() && service.saved().isEmpty(), "new directory reused the first password");
        service.start(false, "127.0.0.1", number, "second-user", "second-secret");
        require(service.running() && service.error().isEmpty(), "second service did not save");
    }
    {
        // 失败的尝试不能覆盖上次成功监听的目录或凭据。
        DavService service(profile, first);
        service.start(false, "127.0.0.1", 0, "wrong-user", "bad-draft");
        require(!service.running() && !service.error().isEmpty(), "invalid port accepted");
        DavService login(profile);
        require(login.root() == text(second) && login.resumeAtLogin() && login.running(),
                "login did not restore the last successful listener");
        require(!pb::inspectWebDAV(address, L"second-user", L"second-secret", true), "unexpected vault");
        bool rejected = false;
        try {
            pb::inspectWebDAV(address, L"first-user", L"first-secret", true);
        } catch (const pb::Fault &) {
            rejected = true;
        }
        require(rejected, "credentials from another directory authenticated");
    }
    {
        DavService firstAgain(profile, first);
        firstAgain.start(false, "127.0.0.1", number, "first-user", {});
        require(firstAgain.running() && !pb::inspectWebDAV(address, L"first-user", L"first-secret", true),
                "reopening the first folder did not reuse its credentials");
    }
    // 已下线的网卡和暂时不可用的数据目录均不得导致改绑或自动创建目录。
    ServiceProfiles store(profile);
    store.save({text(second), "192.0.2.199", "test", "test-secret", number, false});
    DavService offline(profile);
    require(!offline.resumeAtLogin() && !offline.running() && !offline.error().isEmpty(), "rebound another adapter");
    const auto missing = base / L"missing";
    store.save({text(missing), "127.0.0.1", "test", "test-secret", number, false});
    DavService absent(profile);
    require(absent.resumeAtLogin() && !absent.running() && !std::filesystem::exists(missing), "missing root recreated");
    const auto bytes = pb::readFile(file);
    const QByteArray encrypted(reinterpret_cast<const char *>(bytes.data()), bytes.size());
    const QString password = "first-secret";
    require(!encrypted.contains(password.toUtf8())
            && !encrypted.contains(QByteArray(reinterpret_cast<const char *>(password.utf16()), password.size() * 2))
            && !std::filesystem::exists(first / file.filename()), "plaintext or published credentials");
    const pb::Bytes damaged{1, 2, 3};
    pb::writeAtomic(file, damaged);
    DavService invalid(profile);
    require(invalid.resumeAtLogin() && !invalid.running() && !invalid.error().isEmpty()
            && pb::readFile(file) == damaged, "unreadable profile was silently replaced");
}
} // namespace qtCheck
