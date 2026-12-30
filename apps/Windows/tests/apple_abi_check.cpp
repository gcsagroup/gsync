// 在 Windows 执行 Swift 实际调用的 C 接口；系统随机数和传输由本机测试适配，Darwin 签名和界面另行验收。
#include "vault.hpp"
#include "include/UnifiedVault.h"
#include "vault_platform.hpp"
#include "vault_transport.hpp"
#include "attachment_blocks.hpp"
#include <objbase.h>
#include <iostream>
namespace pb {
// 与 Darwin 探测保持同一契约，Windows 使用产品中的 DAV 目录解析器。
bool appleInspect(const char* url,const char* user,const char* access,const std::string& identity,PBCancelled){
    return inspectWebDAV(wide(url),wide(user),wide(access),true,identity);
}
std::string appleUUID(){
    GUID id{}; wchar_t out[40]{};
    if(FAILED(CoCreateGuid(&id)) || StringFromGUID2(id,out,40)!=39) throw Fault("无法生成测试标识。");
    auto s=utf8(std::wstring_view(out+1,36));
    for(auto& c:s) if(c>='A' && c<='F') c+=32;
    return s;
}
// 模拟服务已提交、随后的核对请求也暂时断网。恢复网络后由同一会话核对原修订。
bool hideReceipt=false, unreachable=false;
class ReceiptLink final : public VaultTransport {
    std::shared_ptr<VaultTransport> inner_;
public:
    explicit ReceiptLink(std::shared_ptr<VaultTransport> inner):inner_(std::move(inner)) {}
    ObjectResponse fetch(std::string_view name,std::string_view tag) override {
        if(unreachable) throw Fault("合成断线");
        return inner_->fetch(name,tag);
    }
    ObjectResponse publish(std::string_view name,const Bytes& data,std::string_view tag) override {
        auto result=inner_->publish(name,data,tag);
        if(hideReceipt && name=="manifest.pbv") { hideReceipt=false; unreachable=true; throw Fault("合成回执丢失"); }
        return result;
    }
};
std::shared_ptr<VaultTransport> appleDAV(const char* url,const char* user,const char* access){
    return std::make_shared<ReceiptLink>(vaultWebDAV(wide(url),wide(user),wide(access)));
}
}
using namespace pb;
namespace {
void ensure(bool valid,const char* message){ if(!valid) throw Fault(message); }
using Session=std::unique_ptr<PBVault,decltype(&pb_close)>;
Json call(PBVault* vault,const char* op,const Json& args) {
    PBBuffer result{},error{};
    if(!pb_call(vault,op,args.dump().c_str(),&result,&error)) {
        std::string message(reinterpret_cast<char*>(error.data),error.size); pb_release(error); throw Fault(message);
    }
    auto value=Json::parse(result.data,result.data+result.size); pb_release(result); return value;
}
// 模拟 iOS 在已打开的菜单中确认删除。只修改合成备份，过期或失效选择不能发布新修订。
void checkAttachmentRemoval(PBVault* vault, const Json& itemID) {
    const auto detail = [&] { return call(vault, "detail", {{"id", itemID}}); };
    const auto before = detail();
    const auto& original = before.at("item").at("attachments").front();
    auto withDuplicate = call(vault, "attach", {{"books", false}, {"id", itemID}, {"expected", before.at("id")},
        {"name", original.at("name")}, {"data", base64(Bytes{1, 2, 3})}});
    const auto added = withDuplicate.at("item").at("attachments").back().at("id");
    const auto remove = [&](const Json& target, const Json& version) {
        return call(vault, "removeAttachment", {{"books", false}, {"id", itemID},
            {"expected", version}, {"attachment", target}});
    };
    const auto rejected = [&](const Json& target, const Json& version) {
        try { remove(target, version); }
        catch (const Fault&) { return detail() == withDuplicate; }
        return false;
    };
    const auto& current = withDuplicate.at("id");
    ensure(rejected(original.at("id"), before.at("id")), "旧确认删除了新版本附件");
    ensure(rejected("", current) && rejected(itemID, current), "无效的附件 ID 产生了修订");
    const auto remaining = remove(added, current);
    ensure(remaining.at("item") == before.at("item") && detail() == remaining, "删除误伤同名附件或其他字段");
    const auto empty = remove(original.at("id"), remaining.at("id"));
    ensure(!empty.at("deleted").get<bool>() && empty.at("item").at("attachments").empty(),
        "删除最后一个附件时误删条目");
}

// 预备文件不会创建账号。只在所有名称与摘要匹配后一次发布，同名文件也必须独立可读。
void checkNewAccountFiles(PBVault* vault) {
    const auto before=call(vault,"snapshot",{{"books",false}});
    const Bytes first{1,2,3},second{};
    auto prepare=[&](int index,const Bytes& data) {
        call(vault,"prepareLoginFile",{{"index",index},{"name","sample.txt"},{"data",base64(data)}});
    };
    prepare(0,first);
    prepare(1,second);
    auto request=Json{{"books",false},{"kind","login"},{"title","attachments"},{"username","fixture"},
        {"password","fixture"},{"newFiles",Json::array({
            {{"name","sample.txt"},{"digest",attachmentBlocks::hash(first)}},
            {{"name","sample.txt"},{"digest","mismatch"}}})}};
    bool rejected=false;
    try { call(vault,"save",request); } catch(const Fault&) { rejected=true; }
    ensure(rejected && call(vault,"snapshot",{{"books",false}})==before,"附件失败时发布了账号");
    call(vault,"clearLoginFiles",Json::object());
    prepare(0,first);
    prepare(1,second);
    request.at("newFiles").at(1).at("digest")=attachmentBlocks::hash(second);
    auto revision=call(vault,"save",request);
    auto item=revision.at("item");
    const auto& files=item.at("attachments");
    ensure(revision.at("parents").empty() && files.size()==2 && files.at(0).at("id")!=files.at(1).at("id"),
           "新账号首版缺少附件");
    for(size_t i=0;i<files.size();++i) {
        auto data=call(vault,"attachment",{{"id",item.at("id")},{"attachment",files.at(i).at("id")}});
        ensure(decode64(data.get<std::string>())==(i==0?first:second),"新账号附件正文不匹配");
    }
}

// 在本地与直连库验证同一套助手权限、过期预览保护和批量移动契约。
void checkClassification(PBVault* vault) {
    auto add=[&](std::string name) {
        return call(vault,"save",{{"books",true},{"kind","bookmark"},{"title",name},
            {"url","https://example.test/"+name},{"notes","private-note"}}).at("item").at("id").get<std::string>();
    };
    auto catalog=[&] { return call(vault,"assistantCatalog",Json::object()); };
    auto first=add("first");
    auto before=catalog();
    auto second=add("second");
    auto current=catalog();
    for(const auto& row:current.at("rows")) {
        ensure(!row.contains("notes") && !row.contains("fields") && !row.contains("attachments") &&
            (row.at("kind")=="folder" || row.at("kind")=="bookmark"),"助手读取了非收藏字段");
    }
    Json move={{"id",first},{"newFolder","分类"}};
    auto reject=[&](Json generation,Json moves) {
        try { call(vault,"classify",{{"generation",generation},{"moves",moves}}); }
        catch(const Fault&) { return; }
        throw Fault("未拒绝无效分类");
    };
    reject(before.at("generation"),Json::array({move}));
    reject(current.at("generation"),Json::array({move,move}));
    reject(current.at("generation"),Json::array({{{"id",first},{"newFolder","../bad"}}}));
    ensure(catalog().at("generation")==current.at("generation"),"无效分类产生了部分写入");
    auto moves=Json::array({move,{{"id",second},{"newFolder","分类"}}});
    call(vault,"classify",{{"generation",current.at("generation")},{"moves",moves}});
    auto detail=[&](std::string id) {return call(vault,"detail",{{"books",true},{"id",id}}).at("item");};
    auto item=detail(first);
    ensure(item.at("notes")=="private-note" && item.at("parentID")==detail(second).at("parentID")
        && detail(item.at("parentID").get<std::string>()).at("title")=="分类","分类未复用目录或修改了备注");
}
Session open(const Path& file,int create,const char* key) {
    PBBuffer error{}; auto vault=pb_local(pathUTF8(file).c_str(),key,create,&error);
    if(!vault) {
        std::string message(reinterpret_cast<char*>(error.data),error.size); pb_release(error); throw Fault(message);
    }
    return {vault,pb_close};
}
}
int wmain(int argc,wchar_t** argv) {
    if(argc!=2 && argc!=3) return 2;
    try {
        Path root=argv[1], file=root/"apple.gsync", backup=root/"restored.gsync";
        auto vault=open(file,true,"abi-fixture"); auto v=vault.get();
        // 创建后可直接领取一次；已有库先复验主密码。用户保存的材料须能重新打开该文件。
        auto material=pb_take_recovery_key(v);
        ensure(material.data && material.size==32,"创建结果缺少恢复材料");
        auto encoded=base64(Bytes(material.data,material.data+material.size));
        pb_release(material);
        ensure(!pb_take_recovery_key(v).data,"重复领取创建密钥");
        PBBuffer openError{};
        Session recovered(pb_local(pathUTF8(file).c_str(),encoded.c_str(),0,&openError),pb_close);
        secureClear(encoded.data(),encoded.size());
        ensure(recovered && call(recovered.get(),"identity",Json::object())==call(v,"identity",Json::object()),"恢复密钥未打开原保险库");
        ensure(!pb_take_recovery_key(recovered.get()).data,"普通会话被误作新建");
        PBBuffer failure{};
        ensure(!pb_verify_recovery_password(recovered.get(),"wrong",&failure),"错误口令放行密钥");
        pb_release(failure);
        ensure(!pb_take_recovery_key(recovered.get()).data,"验证失败后可以取密钥");
        ensure(pb_verify_recovery_password(recovered.get(),"abi-fixture",&failure),"正确主密码无法补存密钥");
        auto again=pb_take_recovery_key(recovered.get());
        ensure(again.data && again.size==32,"补存缺少密钥"); pb_release(again);
        recovered.reset();
        auto folderPage=call(v,"directory",{{"parent",""}});
        auto roots=folderPage.at("rows");
        ensure(roots.size()==2,"ABI 根目录错误");
        // 缺失目标的修改不能转成新建操作，即使同时附带合法类型和附件也不能产生修订。
        for(const auto op:{"attach","removeAttachment","delete","recover"}) {
            bool refused=false;
            try { call(v,op,{{"books",false},{"kind","login"},{"name","orphan.bin"},{"data","AA=="}}); }
            catch(const Fault&) { refused=true; }
            ensure(refused,"无目标的条目操作意外成功");
        }
        ensure(call(v,"directory",{{"parent",""}}).at("generation")==folderPage.at("generation"),
               "无目标请求改变了保险库版本");
        auto row=call(v,"save",{{"books",false},{"kind","login"},{"title","ABI sample"},{"username","sample"},
            {"password","synthetic-test"},{"url","https://apple.example.test/login"}});
        auto id=row.at("item").at("id");
        auto page=call(v,"directory",{{"parent",""},{"after",roots.back().at("id")},{"order",roots.back().at("order")},{"generation",folderPage.at("generation")}});
        ensure(!page.at("continuing").get<bool>() && page.at("rows")==roots,"旧游标未重置");
        auto next=call(v,"directory",{{"parent",""},{"after",roots.back().at("id")},{"order",roots.back().at("order")},{"generation",page.at("generation")}});
        ensure(next.at("continuing").get<bool>() && next.at("rows").empty(),"相同版本的游标错误");
        auto original=call(v,"attach",{{"books",false},{"id",id},{"expected",row.at("id")},{"name","sample.bin"},
            {"data",base64(Bytes(262151,0x33))}});
        auto attachment=original.at("item").at("attachments").at(0).at("id");
        ensure(call(v,"site",{{"origin","https://apple.example.test"}}).size()==1 &&
               call(v,"site",{{"origin","https://elsewhere.example.test"}}).empty(),"ABI 站点隔离错误");
        auto state=call(v,"snapshot",{{"books",false},{"origin","https://apple.example.test"}});
        auto follow=state.at("revisions").at(0);
        follow["parents"]=Json::array({follow.at("id")}); follow["id"]=appleUUID();
        follow["time"]["milliseconds"]=follow.at("time").at("milliseconds").get<int64_t>()+1;
        follow["item"]["title"]="updated";
        call(v,"commit",{{"books",false},{"generation",state.at("generation")},{"revisions",Json::array({follow})}});
        call(v,"backup",{{"path",pathUTF8(backup)},{"password","backup-fixture"},{"replace",false}});
        auto restored=open(backup,false,"backup-fixture");
        ensure(call(restored.get(),"detail",{{"id",id}}).at("item").at("title")=="updated","ABI 备份缺失最新修订");
        ensure(decode64(call(restored.get(),"attachment",{{"id",id},{"attachment",attachment}}).get<std::string>())==Bytes(262151,0x33),
               "ABI 备份附件不完整");
        auto device=open(file,2,call(v,"deviceKey",Json::object()).get<std::string>().c_str());
        auto removed=call(v,"delete",{{"books",false},{"id",id},{"expected",follow.at("id")}});
        ensure(call(device.get(),"list",{{"trash",true}}).size()==1,"ABI 回收站错误");
        call(v,"recover",{{"books",false},{"id",id},{"expected",removed.at("id")}});
        checkClassification(v);
        if(argc==3) {
            const auto address=utf8(argv[2]);
            // 探测不能写库。错误主密码、锁定和错误库身份都必须拒绝；成功后只用远端密钥续传。
            std::string resume;
            auto sync=[&](PBVault* source,int mode,const char* password,bool locked=false) {
                PBBuffer key{},failure{};
                int status=pb_sync(source,mode,address.c_str(),"fixture","fixture-only",password,
                    locked ? +[](){return 1;} : +[](){return 0;},&key,&failure);
                if(key.data) resume=base64(Bytes(key.data,key.data+key.size));
                pb_release(key); pb_release(failure);
                return status;
            };
            ensure(sync(v,0,"")==1 && !sync(v,2,"wrong") && sync(v,0,"")==1,"探测或错误密码写入了目录");
            ensure(sync(v,2,"abi-fixture")==1 && !resume.empty(),"未能建立同步");
            ensure(sync(restored.get(),0,"")==2 && !sync(restored.get(),2,"backup-fixture"),"未复核空目录");
            ensure(sync(restored.get(),1,"abi-fixture")!=0,"同一保险库连接失败");
            auto other=open(root/"other.gsync",true,"other-fixture");
            ensure(!sync(other.get(),0,"") && !sync(other.get(),1,"abi-fixture"),"接受了不同身份的库");
            PBBuffer error{};
            Session remote(pb_remote(address.c_str(),"fixture","fixture-only","abi-fixture",0,&error),pb_close);
            ensure(remote && call(remote.get(),"site",{{"origin","https://apple.example.test"}}).size()==1,"ABI 远端索引恢复失败");
            ensure(call(remote.get(),"attachment",{{"id",id},{"attachment",attachment}})==call(restored.get(),"attachment",{{"id",id},{"attachment",attachment}}),
                   "ABI 远端附件恢复失败");
            auto request=Json{{"books",false},{"kind","login"},{"title","receipt"},{"url","https://receipt.example.test/"},
                              {"username","fixture"},{"password","fixture"}};
            hideReceipt=true; bool pending=false;
            try {(void)call(remote.get(),"save",request);} catch(const Fault&){pending=true;}
            ensure(pending && unreachable,"没有模拟到待确认写入");
            unreachable=false;
            (void)call(remote.get(),"save",request);
            ensure(call(remote.get(),"site",{{"origin","https://receipt.example.test"}}).size()==1,"重复保存了回执丢失的新账号");
            request["url"]="https://upload.example.test/";
            call(v,"save",request);
            ensure(!sync(v,3,resume.c_str(),true) && !sync(v,3,"wrong"),"锁定或错误授权仍在同步");
            ensure(sync(v,3,resume.c_str())==2 && sync(v,3,resume.c_str())==1,"双向同步或重复合并失败");
            ensure(call(v,"site",{{"origin","https://receipt.example.test"}}).size()==1 &&
                   call(remote.get(),"site",{{"origin","https://upload.example.test"}}).size()==1,"同步后两端不一致");
            checkClassification(remote.get());
        }
        checkAttachmentRemoval(restored.get(), id);
        checkNewAccountFiles(restored.get());
        bool rejected=false;
        try { (void)open(backup,false,"wrong"); } catch(const Fault&){rejected=true;}
        ensure(rejected,"ABI 接受错误主密码");
        std::cout<<"Apple C ABI local create, site, scoped snapshot, commit, chunks, backup, restore and assistant classification passed\n";
        return 0;
    } catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 1;}
}
