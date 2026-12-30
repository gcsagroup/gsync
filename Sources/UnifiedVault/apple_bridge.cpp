// Swift 只持有不透明句柄。此处复用原生事务、索引、附件和备份实现，异常不会穿过 C ABI。
#include "include/UnifiedVault.h"
#include "vault_platform.hpp"
#include "sql_vault.hpp"
#include "remote_vault.hpp"
#include "attachment_blocks.hpp"
#include "bookmark_roots.hpp"
#include <chrono>
#include <cstdlib>
namespace pb {
std::string appleUUID();
bool appleInspect(const char*,const char*,const char*,const std::string&,PBCancelled);
std::shared_ptr<VaultTransport> appleDAV(const char*,const char*,const char*);
}
using namespace pb;
struct PendingWrite {
    UnconfirmedCommit receipt;
    bool books;
    Bytes request;
    Json revisions;
};
struct PBVault {
    std::shared_ptr<RevisionStore> store;
    std::string device;
    std::optional<PendingWrite> pending;
    bool canPresentKey;
    // 仅供当前绑定的独立连接使用。断开、换库或锁定后销毁整个句柄。
    int64_t localVersion=-1, remoteVersion=-1;
    // 仅在提交新账号期间逐个构造附件清单，避免把多份 10 MiB 正文放进同一 JSON。
    // 这里没有文件正文，后续保存只接受当前句柄生成的引用。
    Json loginFiles=Json::array();
};
namespace {
Path fromUTF8(std::string_view text) {
    return Path(std::u8string(text.begin(),text.end()));
}
PBBuffer copy(std::string_view s) {
    auto* p=static_cast<unsigned char*>(std::malloc(s.size()+1));
    if(!p) throw std::bad_alloc();
    std::memcpy(p,s.data(),s.size()); p[s.size()]=0; return {p,s.size()};
}
template<class F> PBVault* openStore(PBBuffer* error,int mode,F open) {
    try {
        if(mode<0 || mode>2) throw Fault("保险库打开方式无效。");
        return new PBVault{open(),appleUUID(),std::nullopt,mode==1};
    }
    catch(const std::exception& e) { *error=copy(e.what()); return nullptr; }
}
Json summaries(const std::vector<Entry>& entries) {
    Json rows=Json::array();
    for(const auto& e:entries) rows.push_back({{"id",e.id},{"title",e.title},{"kind",e.kind},{"parent",e.parent},
        {"order",e.order},{"username",e.username},{"url",e.url}});
    return rows;
}
// 新修订只基于编辑器实际打开的版本。其他会话改变同一条目时拒绝陈旧的表单。
Bytes requestDigest(std::string_view op,const Json& request) {
    auto serialized=request.dump(); Bytes bytes(op.begin(),op.end());
    bytes.insert(bytes.end(),serialized.begin(),serialized.end());
    auto digest=sha256(bytes); secureClear(bytes.data(),bytes.size()); secureClear(serialized.data(),serialized.size());
    return digest;
}
void publish(PBVault& session,bool books,int64_t base,const Json& revisions,std::string_view op,const Json& request) {
    try {
        const auto& rows=revisions.get_ref<const Json::array_t&>();
        if(op=="classify") commitBookmarkPlan(*session.store,base,rows);
        else session.store->commit(books,base,rows);
    }
    catch(const UnconfirmedCommit& error) {
        session.pending=PendingWrite{error,books,requestDigest(op,request),revisions}; throw;
    }
}
Json makeRevision(const std::string& device,const Json& prior,const Json& item,bool deleted) {
    auto clock=std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
    int64_t time=clock; uint64_t counter=0;
    if(!prior.is_null() && time<=prior.at("time").at("milliseconds").get<int64_t>()) {
        time=prior.at("time").at("milliseconds"); counter=prior.at("time").at("counter").get<uint64_t>();
        if(counter==UINT64_MAX) throw Fault("修订时钟超限。");
        ++counter;
    }
    return {{"id",appleUUID()},{"deviceID",device},{"item",item},{"deleted",deleted},
        {"parents",prior.is_null()?Json::array():Json::array({prior.at("id")})},{"time",{{"milliseconds",time},{"counter",counter}}}};
}

// 仅接受本机预览中勾选的收藏标识。重读原始修订，只替换父目录，不把模型文本当作条目正文。
Json classify(PBVault& session,const Json& request) {
    auto& store=*session.store;
    const auto base=request.at("generation").get<int64_t>();
    const auto& moves=request.at("moves");
    if(!moves.is_array() || moves.empty() || moves.size()>12 || store.generation()!=base)
        throw Fault("收藏已变化，请重新整理。");
    Json rows=Json::array();
    std::set<std::string> seen;
    std::map<std::string,std::string> created;
    auto order=store.maxOrder(true);
    for(const auto& move:moves) {
        auto id=move.at("id").get<std::string>();
        auto prior=store.revision(true,id);
        auto item=prior.at("item");
        if(!seen.insert(id).second || prior.at("deleted")!=false || item.at("kind")!="bookmark")
            throw Fault("收藏不可移动。");
        auto parent=move.value("folder",std::string{});
        auto name=move.value("newFolder",std::string{});
        if(!name.empty()) {
            if(!parent.empty() || name.size()>256 || name=="." || name==".." ||
               name.find_first_not_of(" \t\n\r")==name.npos || name.find_first_of("/\\:")!=name.npos ||
               std::any_of(name.begin(),name.end(),[](unsigned char c){return c<32;}))
                throw Fault("分类目录名称无效。");
            if(!created.contains(name)) {
                if(order==INT64_MAX) throw Fault("条目顺序超限。");
                auto folder=appleUUID();
                Json directory={{"id",folder},{"parentID",bookmarkToolbar},{"kind","folder"},{"title",name},
                    {"order",++order},{"notes",""},{"fields",Json::object()},{"urls",Json::array()},
                    {"tags",Json::array()},{"attachments",Json::array()},{"sourceData",Json::object()}};
                rows.push_back(makeRevision(session.device,nullptr,directory,false));
                created.emplace(name,folder);
            }
            parent=created.at(name);
        } else {
            auto target=store.revision(true,parent);
            if(target.at("deleted")!=false || target.at("item").at("kind")!="folder")
                throw Fault("目标目录已变化。");
        }
        item["parentID"]=parent;
        rows.push_back(makeRevision(session.device,prior,item,false));
    }
    publish(session,true,base,rows,"classify",request);
    return true;
}

// 桥接层拥有解码或读回的临时正文。无论上传、编码或校验是否成功都要清空这份副本。
struct AttachmentBuffer {
    Bytes bytes;
    ~AttachmentBuffer() { secureClear(bytes.data(),bytes.size()); }
};

// 新建账号和既有条目共用同一个附件入口。拒绝超长编码，解码后仍由分块层核对实际字节数。
Json makeAttachment(RevisionStore& store,const Json& request,const std::string& id,const Json& prior) {
    const auto& encoded=request.at("data").get_ref<const std::string&>();
    if(encoded.size()>4*((attachmentBlocks::maximum+2)/3)) throw Fault("单个附件不能超过 10 MiB。");
    AttachmentBuffer data{decode64(encoded)};
    return attachmentBlocks::create(store,id,request.at("name"),data.bytes,prior);
}

// 每次提交从序号零开始。暂存块不会创建条目或独立修订，只有最终 save 才发布附件引用。
Json prepareLoginFile(PBVault& session,const Json& request) {
    // 待确认写入由 save 对比完整请求后核对或重交原修订，不能为重试再次上传正文。
    if(session.pending) return true;
    auto index=request.at("index").get<int64_t>();
    if(index==0) session.loginFiles.clear();
    if(index<0 || index>=100 || static_cast<size_t>(index)!=session.loginFiles.size())
        throw Fault("附件清单无效或数量已达上限。");
    session.loginFiles.push_back(makeAttachment(*session.store,request,appleUUID(),nullptr));
    return true;
}

Json revise(PBVault& session,const Json& request,std::string_view op) {
    auto& store=*session.store;
    bool books=request.at("books");
    auto gen=store.generation();
    auto id=request.value("id",std::string{});
    // 只有明确保存新条目才允许分配身份。缺少目标的删除、恢复和附件操作不能创建空条目。
    if(id.empty() && op!="save") throw Fault("请选择已有条目。");
    Json prior=nullptr,item;
    if(!id.empty()) {
        prior=store.revision(books,id);
        if(prior.at("id")!=request.at("expected") || prior.at("deleted")!=(op=="recover") || bookmarkRoot(id))
            throw Fault("条目已变化或不能修改。");
        item=prior.at("item");
    } else {
        id=appleUUID();
        auto order=store.maxOrder(books); if(order==INT64_MAX) throw Fault("条目顺序超限。");
        item={{"id",id},{"order",order+1},{"kind",request.at("kind")},{"notes",""},{"fields",Json::object()},
              {"urls",Json::array()},{"tags",Json::array()},{"attachments",Json::array()},{"sourceData",Json::object()}};
        if(books) {
            auto parent=request.value("parent",std::string(bookmarkToolbar));
            if(parent.empty()) parent=bookmarkToolbar;
            auto folder=store.revision(true,parent);
            if(folder.at("deleted")==true || folder.at("item").at("kind")!="folder") throw Fault("请选择有效目录。");
            item["parentID"]=parent;
        }
    }
    if(op=="save") {
        const auto kind=item.at("kind").get<std::string>();
        if((books && kind!="bookmark" && kind!="folder") || (!books && kind!="login")) throw Fault("此条目只支持查看。");
        auto title=request.at("title").get<std::string>();
        if(title.find_first_not_of(" \t\r\n")==std::string::npos || title.size()>8192) throw Fault("请输入有效标题。");
        item["title"]=title; item["notes"]=request.value("notes",std::string{});
        if(kind!="folder") item["urls"][0]=request.value("url",std::string{});
        if(kind=="login") { item["fields"]["username"]=request.at("username"); item["fields"]["password"]=request.at("password"); }
        if(request.contains("newFiles")) {
            // 保存请求只含有序名称与摘要，重试时不依赖重新生成的块引用和随机 ID。
            const auto& expected=request.at("newFiles");
            if(!prior.is_null() || books || kind!="login" || !expected.is_array() || expected.empty() ||
               expected.size()!=session.loginFiles.size()) throw Fault("新增账号的附件清单不匹配。");
            for(size_t i=0;i<expected.size();++i) {
                const auto& file=session.loginFiles.at(i);
                if(expected.at(i).at("name")!=file.at("name") || expected.at(i).at("digest")!=file.at("digest"))
                    throw Fault("附件内容已变化，请移除后重新选择。");
            }
            item.at("attachments").swap(session.loginFiles);
        }
    } else if(op=="attach" || op=="removeAttachment") {
        auto& parts=item.at("attachments");
        const auto target=request.value("attachment",std::string{});
        auto it=std::find_if(parts.begin(),parts.end(),[&](const auto& p){return p.at("id")==target;});
        if(op=="removeAttachment") {
            // 只在确认过的父修订上按 ID 移除引用。历史和其他条目仍可读取共用的不可变块。
            if(target.empty() || it==parts.end()) throw Fault("附件不存在。");
            parts.erase(it);
        } else {
            if(target.empty()?parts.size()>=100:it==parts.end()) throw Fault("附件不存在或数量已达上限。");
            auto part=makeAttachment(store,request,target.empty()?appleUUID():target,it==parts.end()?Json{}:*it);
            if(it==parts.end()) parts.push_back(std::move(part)); else *it=std::move(part);
        }
    } else if(op=="delete" && item.at("kind")=="folder" && !store.directory(id,{},1).empty()) throw Fault("请先移出或删除目录中的条目。");
    auto revision=makeRevision(session.device,prior,item,op=="delete");
    publish(session,books,gen,Json::array({revision}),op,request); return revision;
}
Json dispatch(PBVault& handle,std::string_view op,const Json& req) {
    auto& store=*handle.store;
    const bool books=req.value("books",false);
    if(op=="deviceKey") {
        if(!dynamic_cast<const SqlVault*>(&store)) throw Fault("设备解锁只适用于本地文件。");
        auto key=store.recoveryKey(); auto encoded=base64(key); secureClear(key.data(),key.size()); return encoded;
    }
    if(op=="syncIdentity") {
        auto local=dynamic_cast<SqlVault*>(&store);
        if(!local) throw Fault("仅本地保险库可开启同步。");
        return local->identity()+"."+base64(local->fileSalt());
    }
    if(op=="identity") return store.identity();
    if(op=="prepareLoginFile") return prepareLoginFile(handle,req);
    if(op=="clearLoginFiles") { handle.loginFiles.clear(); return true; }
    if(op=="snapshot") {
        const auto generation=store.generation();
        Json rows=Json::array();
        if(req.contains("origin")) {
            auto origin=req.at("origin").get<std::string>();
            for(const auto& row:store.site(origin)) rows.push_back(store.revision(false,row.id));
        } else rows=store.current(books);
        if(generation!=store.generation()) throw Fault("读取期间保险库已变化，请重试。");
        return {{"name",store.name()},{"kind",books?"bookmarks":"vault"},{"generation",generation},{"retired",false},{"revisions",rows}};
    }
    // 助手仅读取未删除收藏的摘要，不加载密码空间和条目私有字段。
    if(op=="assistantCatalog") {
        auto base=store.generation();
        Json rows=Json::array();
        for(const auto& row:store.summaries(true,false)) {
            if(row.kind=="folder" || (row.kind=="bookmark" && !row.url.empty()))
                rows.push_back({{"id",row.id},{"title",row.title},{"parent",row.parent},{"url",row.url},{"kind",row.kind}});
        }
        if(base!=store.generation()) throw Fault("读取期间收藏已变化。");
        return {{"generation",base},{"rows",rows}};
    }
    // 单条编辑统一进入未确认写入的回执核对，重试删除时不能再次提交同一条修订。
    const bool editing=op=="save" || op=="delete" || op=="recover" || op=="attach" || op=="removeAttachment";
    const bool writing=op=="classify" || op=="commit" || editing;
    if(writing && handle.pending) {
        const auto& previous=*handle.pending;
        const bool same=previous.request==requestDigest(op,req);
        const bool saved=store.confirmed(previous.receipt);
        if(!same) {
            if(saved) handle.pending.reset();
            throw Fault(saved?"上次修改已保存，请刷新后再试。":"上次保存待确认，请先重试原操作。");
        }
        auto rows=previous.revisions;
        if(!saved) publish(handle,previous.books,previous.receipt.base,rows,op,req);
        handle.pending.reset();
        return (op=="commit" || op=="classify")?Json(true):rows.at(0);
    }
    if(op=="classify") return classify(handle,req);
    if(op=="commit") {
        auto rows=req.at("revisions");
        for(auto& revision:rows) {
            // Foundation 的 UUID 编码为大写；只规范化协议身份，标题、URL 和附加字段保持原样。
            auto normalize=[](Json& value){
                auto& s=value.get_ref<std::string&>();
                for(auto& c:s) if(c>='A' && c<='F') c+=32;
            };
            normalize(revision.at("id")); normalize(revision.at("deviceID"));
            for(auto& parent:revision.at("parents")) normalize(parent);
            auto& item=revision.at("item"); normalize(item.at("id"));
            if(item.contains("parentID")) normalize(item.at("parentID"));
            for(auto& part:item.at("attachments")) normalize(part.at("id"));
        }
        publish(handle,books,req.at("generation"),rows,op,req); return true;
    }
    if(op=="directory") {
        const auto generation=store.generation();
        const bool continuing=req.value("generation",int64_t{-1})==generation && req.contains("after");
        PageAfter cursor;
        if(continuing) cursor={req.at("order"),req.at("after")};
        auto rows=summaries(store.directory(req.at("parent").get<std::string>(),cursor,65));
        if(generation!=store.generation()) throw Fault("读取期间保险库已变化，请刷新目录。");
        return {{"rows",rows},{"generation",generation},{"continuing",continuing}};
    }
    if(op=="list") return summaries(store.summaries(books,req.value("trash",false)));
    if(op=="site") return summaries(store.site(req.at("origin").get<std::string>()));
    if(op=="detail") return store.revision(books,req.at("id").get<std::string>());
    if(editing) return revise(handle,req,op);
    if(op=="attachment") {
        auto record=store.revision(books,req.at("id").get<std::string>());
        if(record.at("deleted")==true || (req.contains("expected") && record.at("id")!=req.at("expected")))
            throw Fault("条目已变化，请重新打开附件。");
        for(const auto& part:record.at("item").at("attachments")) if(part.at("id")==req.at("attachment")) {
            AttachmentBuffer data{attachmentBlocks::read(store,part)};
            return base64(data.bytes);
        }
        throw Fault("附件不存在。");
    }
    if(op=="restoreRemote") {
        auto local=dynamic_cast<const SqlVault*>(&store);
        if(!local) throw Fault("请先打开本地加密备份。");
        auto get=[&](const char* field){return req.at(field).get_ref<const std::string&>().c_str();};
        restoreRemoteVault(appleDAV(get("address"),get("user"),get("access")),get("password"),*local); return true;
    }
    if(op=="backup") {
        SqlVault::backup(store,fromUTF8(req.at("path").get<std::string>()),req.at("password").get<std::string>(),req.at("replace")); return true;
    }
    throw Fault("未知保险库操作。");
}
}
extern "C" PBVault* pb_local(const char* path,const char* pass,int create,PBBuffer* error) {
    return openStore(error,create,[&] {
        auto file=fromUTF8(path);
        if (create==1) return SqlVault::create(file,pass);
        if (create==2) return SqlVault::open(file,pass,true);
        return SqlVault::unlock(file,pass);
    });
}
extern "C" PBVault* pb_remote(const char* url,const char* user,const char* access,const char* pass,int create,PBBuffer* error) {
    return openStore(error,create,[&]{return openRemoteVault(appleDAV(url,user,access),pass,create==1,create==2);});
}
// 新建或重新验证主密码后可领取一次材料；密钥不进入通用 JSON 或浏览器消息。
extern "C" int pb_verify_recovery_password(PBVault* vault,const char* password,PBBuffer* error) {
    if(!vault || !password) return 0;
    vault->canPresentKey=false;
    try { vault->store->verifyMasterPassword(password); vault->canPresentKey=true; return 1; }
    catch(const std::exception& e) { *error=copy(e.what()); return 0; }
}
extern "C" PBBuffer pb_take_recovery_key(PBVault* vault) {
    if(!vault || !vault->canPresentKey) return {};
    try {
        auto key=vault->store->recoveryKey();
        struct Wipe { Bytes& value; ~Wipe(){secureClear(value.data(),value.size());} } wipe{key};
        auto result=copy(std::string_view(reinterpret_cast<const char*>(key.data()),key.size()));
        vault->canPresentKey=false;
        return result;
    } catch (...) { return {}; }
}
namespace {
// Swift Task 的取消标记只在调用栈内读取。即使锁定时服务器仍在响应，也禁止下一次读写。
class SyncTransport final : public VaultTransport {
    std::shared_ptr<VaultTransport> inner;
    PBCancelled cancelled;
    void check() const { if(cancelled()) throw Fault("保险库已锁定。"); }
public:
    SyncTransport(std::shared_ptr<VaultTransport> source,PBCancelled stop):inner(std::move(source)),cancelled(stop) {}
    ObjectResponse fetch(std::string_view name,std::string_view tag) override {
        check(); auto result=inner->fetch(name,tag); check(); return result;
    }
    ObjectResponse publish(std::string_view name,const Bytes& data,std::string_view tag) override {
        check(); auto result=inner->publish(name,data,tag); check(); return result;
    }
};
}

// 探测和初始化分开，确认时重新检查空目录。续传只接受原远端密钥，绝不自动重建。
extern "C" int pb_sync(PBVault* vault,int mode,const char* url,const char* user,const char* access,
                       const char* credential,PBCancelled cancelled,PBBuffer* key,PBBuffer* error) {
    try {
        auto local=dynamic_cast<SqlVault*>(vault->store.get());
        if(!local || !cancelled || cancelled() || mode<0 || mode>3) throw Fault("同步会话不可用。");
        if(mode==0) return appleInspect(url,user,access,local->identity(),cancelled)?2:1;
        if(!*credential) throw Fault("请输入解锁凭据。");
        auto transport=std::make_shared<SyncTransport>(appleDAV(url,user,access),cancelled);
        std::shared_ptr<RevisionStore> remote;
        const auto before=local->generation();
        bool changed=false;
        if(mode==2) {
            local->verifyMasterPassword(credential);
            if(cancelled() || appleInspect(url,user,access,local->identity(),cancelled))
                throw Fault("同步目录已变化，请返回重新检查。");
            remote=restoreRemoteVault(transport,credential,*local);
            vault->remoteVersion=1;
        } else {
            remote=openRemoteVault(transport,credential,false,mode==3);
            if(remote->identity()!=local->identity()) throw Fault("该目录属于其他保险库，请更换目录。");
            auto version=remote->generation();
            if(mode==3 && version<vault->remoteVersion) throw Fault("远端版本已回退，请检查同步目录。");
            if(mode!=3 || before!=vault->localVersion || version!=vault->remoteVersion)
                changed=synchronizeVault(*local,*remote);
            vault->remoteVersion=version;
        }
        vault->localVersion=before;
        if(mode!=3) {
            auto bytes=remote->recoveryKey();
            struct Wipe { Bytes& value; ~Wipe(){secureClear(value.data(),value.size());} } wipe{bytes};
            *key=copy(std::string_view(reinterpret_cast<const char*>(bytes.data()),bytes.size()));
        }
        return changed?2:1;
    } catch(const std::exception& e) { *error=copy(e.what()); return 0; }
}
extern "C" int pb_call(PBVault* handle,const char* op,const char* json,PBBuffer* result,PBBuffer* error) {
    try { *result=copy(dispatch(*handle,op,Json::parse(json)).dump()); return 1; }
    catch(const std::exception& e){ *error=copy(e.what()); return 0; }
}
extern "C" void pb_release(PBBuffer buffer){ secureClear(buffer.data,buffer.size); std::free(buffer.data); }
extern "C" void pb_close(PBVault* vault){ delete vault; }
