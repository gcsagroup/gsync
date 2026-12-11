// 使用实际 WinHTTP 客户端与 WebDAV 服务验证直连，只有合成凭据。故障注入仅丢弃已发送请求的回执。
#include "remote_vault.hpp"
#include "vault_features.hpp"
#include "vault_wire.hpp"
#include <iostream>

using namespace pb;
namespace {
void check(bool ok, const char* message) { if (!ok) throw std::runtime_error(message); }
class Link final : public VaultTransport {
public:
    explicit Link(std::shared_ptr<VaultTransport> inner) : inner_(std::move(inner)) {}
    std::string missing;
    ObjectResponse fetch(std::string_view name,std::string_view tag) override {
        if(name==missing) return {404,{},{}};
        return inner_->fetch(name,tag);
    }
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
        if(argc==4 && std::wstring_view(argv[3])==L"--restore-backup") {
            auto src=SqlVault::open(argv[2],"backup-test");
            link->drop=true;
            // 主密码也允许是规范 Base64。原始材料认证失败后应使用同一清单按口令解锁。
            const auto password=base64(Bytes(32, 1));
            restoreRemoteVault(link,password,*src);
            auto remote=openRemoteVault(link,password,false);
            check(remote->identity()==src->identity(),"恢复后保险库标识变化");
            // 先取得历史快照，再逐件验证。远端遍历与正文读取分别拥有传输锁。
            std::map<std::string,Json> expected;
            std::vector<Json> attachments;
            src->visitHistory([&](bool,bool winner,const Json& row){expected.emplace(row.at("id"),Json::array({winner,row.at("parents")}));});
            remote->visitHistory([&](bool,bool winner,const Json& row){
                auto it=expected.find(row.at("id"));
                check(it!=expected.end() && it->second==Json::array({winner,row.at("parents")}),"恢复后修订或获胜版本变化");
                expected.erase(it);
                for(const auto& part:row.at("item").at("attachments")) attachments.push_back(part);
            });
            check(expected.empty() && !attachments.empty(),"恢复遗漏历史");
            for(const auto& part:attachments) (void)attachmentBlocks::read(*remote,part);
            auto folders=remote->folders();
            auto folder=std::find_if(folders.begin(),folders.end(),[](const Entry& e){return e.title=="Paged folder";});
            check(folder!=folders.end() && remote->directory(folder->id,{},256).size()==103 &&
                remote->site("https://moved.example.test:8443").size()==1,"重建目录或站点索引失败");
            bool refused=false;
            try {restoreRemoteVault(link,"other",*src);} catch(const Fault&){refused=true;}
            check(refused,"覆盖了已有远端保险库");
            return 0;
        }
        if (argc == 4) {
            auto s=openRemoteVault(link,"fixture-master",false);
            auto passwords=Vault::view(s,argv[2],false);
            if (std::wstring_view(argv[3]) == L"--verify-android") {
                const auto sample=passwords->site("https://moved.example.test:8443").at(0);
                const auto part=passwords->attachments(sample.id).back();
                check(part.at("name")=="Android.bin" && passwords->attachment(sample.id,part.at("id").get<std::string>()).at(4)==7,
                      "Android 远端附件不能用 Windows 解密");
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
        // 模拟第二台设备读到旧的空目录结果，真实服务的首次发布条件必须保住获胜者的清单。
        auto original=link->fetch("manifest.pbv",{}).data;
        link->missing="manifest.pbv";
        bool collision=false;
        try { openRemoteVault(link,"competing-master",true); } catch (const RemoteVaultExists&) { collision=true; }
        link->missing.clear();
        check(collision && link->fetch("manifest.pbv",{}).data==original,"并发新建覆盖了已有保险库");
        // 恢复材料须验证在线清单，并且错误材料不能写入或创建远端库。
        bool rejectedMaster=false;
        try { store->verifyMasterPassword("incorrect"); } catch(const Fault&) { rejectedMaster=true; }
        check(rejectedMaster,"远端补存未验证主密码");
        store->verifyMasterPassword("fixture-master");
        auto raw=store->recoveryKey();
        auto encoded=base64(raw);
        auto recovered=openRemoteVault(link,encoded,false);
        check(recovered->identity()==store->identity(),"远端恢复密钥打开了其他库");
        raw.front()^=1;
        bool invalid=false;
        try { openRemoteVault(link,base64(raw),false); } catch(const Fault&) { invalid=true; }
        check(invalid,"错误恢复密钥被接受");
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
        // 备份仅写入用户明确指定的独立目录，直连客户端配置目录仍应只有设备标识。
        auto backup=std::filesystem::temp_directory_path()/("pbsync-check-"+store->identity()+".pbsync");
        struct Cleanup { Path path; ~Cleanup(){std::error_code ec; std::filesystem::remove(path,ec);} } cleanup{backup};
        featureTest::verify(store,argv[2],backup);
        // 已发布内容在备份期间丢块：整件摘要无法验证，旧备份与已打开的保险库都应保持可用。
        auto previous=readFile(backup);
        auto sample=passwords->site("https://moved.example.test:8443").at(0);
        link->missing=passwords->attachments(sample.id).at(0).at("chunks").at(0).at("ref");
        bool rejected=false;
        try { SqlVault::backup(*store,backup,"replacement",true); } catch(const Fault&) { rejected=true; }
        check(rejected && readFile(backup)==previous,"缺块的备份替换了原文件");
        link->missing.clear();
        // 测试前传入独立的空客户端目录。允许设备身份，禁止在其中生成保险库、密文缓存或队列。
        for (auto& p : std::filesystem::directory_iterator(argv[2]))
            check(p.path().filename()=="device-id" || p.path().filename()=="device-id.lock","出现本地保险库内容");
        std::cout << "Remote vault sessions, conflict, lost acknowledgement and profile writes passed\n";
        return 0;
    } catch(const std::exception& e) { std::cerr << e.what() << '\n'; return 1; }
}
