// 使用实际 WinHTTP 客户端与 WebDAV 服务验证直连，只有合成凭据。故障注入仅丢弃已发送请求的回执。
#include "remote_vault.hpp"
#include "vault_wire.hpp"
#include <iostream>

using namespace pb;
namespace {
void check(bool ok, const char* message) { if (!ok) throw std::runtime_error(message); }
class Link final : public VaultTransport {
public:
    explicit Link(std::shared_ptr<VaultTransport> inner) : inner_(std::move(inner)) {}
    ObjectResponse fetch(std::string_view name,std::string_view tag) override { return inner_->fetch(name,tag); }
    ObjectResponse publish(std::string_view name,const Bytes& bytes,std::string_view tag) override {
        auto response = inner_->publish(name,bytes,tag);
        if (drop && name == "manifest.pbv") { drop = false; throw Fault("合成回执丢失"); }
        return response;
    }
    bool drop{};
private:
    std::shared_ptr<VaultTransport> inner_;
};
}
int wmain(int argc, wchar_t** argv) {
    if (argc != 3 && argc != 4) return 2;
    try {
        auto link = std::make_shared<Link>(vaultWebDAV(argv[1],L"fixture",L"fixture-only"));
        if (argc == 4) {
            auto s=openRemoteVault(link,"fixture-master",false);
            auto passwords=Vault::view(s,argv[2],false);
            if (std::wstring_view(argv[3]) == L"--verify-android") {
                for (const auto& row : passwords->entries())
                    if (row.title == "Android remote" && passwords->detail(row.id).password == "device-test") return 0;
                throw std::runtime_error("无法读回 Android 提交的远端密码");
            }
            bool matched{};
            for (const auto& entry : passwords->entries())
                if (entry.username=="browser-test") matched=passwords->detail(entry.id).password=="updated-web-secret";
            check(matched,"浏览器写入的密码无法用 Windows 解密");
            return 0;
        }
        auto store = openRemoteVault(link,"fixture-master",true);
        auto a = Vault::view(store,argv[2],true), passwords = Vault::view(store,argv[2],false);
        auto other = openRemoteVault(link,"fixture-master",false);
        auto b = Vault::view(other,argv[2],true);
        Entry book;
        book.kind="bookmark"; book.title="remote bookmark"; book.url="https://example.test/";
        const auto id = a->save(book);
        auto stale = other->revision(true,id);
        const auto generation = other->generation();
        book = a->detail(id);
        book.title="updated";
        link->drop=true;
        a->save(book);
        check(b->detail(id).title == "updated", "回执丢失后提交无法读回");
        // 从同一个父版本提交另一个修改。两个历史版本均持久化，新会话可读回赢得排序的版本。
        stale["parents"] = Json::array({stale.at("id")});
        stale["id"]="ffffffff-ffff-4fff-8fff-ffffffffffff";
        stale["time"]["milliseconds"]=INT64_MAX;
        stale["item"]["title"]="concurrent";
        other->commit(true,generation,std::span(&stale,1));
        check(a->detail(id).title=="concurrent","并发修改显示不一致");
        Entry login;
        login.kind="login"; login.title="remote synthetic"; login.password="remote-only-password";
        auto account=passwords->save(login);
        auto newSession=Vault::view(openRemoteVault(link,"fixture-master",false),argv[2],false);
        check(newSession->detail(account).password==login.password,"远端密码无法回读");
        bool refused{};
        try { openRemoteVault(link,"wrong-password",false); } catch(const Fault&) { refused=true; }
        check(refused,"错误主密码获准访问");
        // 测试前传入独立的空客户端目录。允许设备身份，禁止在其中生成保险库、密文缓存或队列。
        for (auto& p : std::filesystem::directory_iterator(argv[2]))
            check(p.path().filename()=="device-id" || p.path().filename()=="device-id.lock","出现本地保险库内容");
        std::cout << "Remote vault sessions, conflict, lost acknowledgement and profile writes passed\n";
        return 0;
    } catch(const std::exception& e) { std::cerr << e.what() << '\n'; return 1; }
}
