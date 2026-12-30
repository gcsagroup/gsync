// WebDAV 直接读写加密对象。清单是唯一提交点，条目历史与索引页不可变，网络失败时不落盘。
#include "remote_vault.hpp"
#include "vault_wire.hpp"
#include "remote_lookup.hpp"
#include "sql_vault.hpp"
#include "vault_sync.hpp"
#include "attachment_blocks.hpp"
#include "bookmark_roots.hpp"
#include "vault_platform.hpp"

namespace pb {
namespace {
constexpr auto manifest = "manifest.pbv";
void check(bool ok, const char* message) { if (!ok) throw Fault(message); }
// 直连提交只使用非负、有符号 64 位代次。拒绝隐式截断，历史回执也必须遵守相同的范围。
int64_t manifestGeneration(const Json& root) {
    const auto& value = root.at("generation");
    check(value.is_number_integer() && (!value.is_number_unsigned() || value.get<uint64_t>() <= INT64_MAX) &&
          value.get<int64_t>() >= 0, "远端清单代次无效。");
    return value.get<int64_t>();
}
std::string hex(const Bytes& data) {
    static constexpr char digits[] = "0123456789abcdef";
    std::string result;
    result.reserve(data.size()*2);
    for (auto b : data) { result.push_back(digits[b >> 4]); result.push_back(digits[b & 15]); }
    return result;
}
std::string objectId(const Bytes& contents) { return hex(sha256(contents)) + ".pbo"; }
std::string bucket(bool books, std::string_view id) {
    check(id.size() == 36 && id.find_first_not_of("0123456789abcdef-") == id.npos, "远端条目标识无效。");
    return std::string(books ? "b/" : "p/") + std::string(id.substr(0,2));
}
std::string text(const Json& object, const char* name) { return object.at(name).get<std::string>(); }
std::string aad(const std::string& id, std::string_view kind) { return "PBsync|3|" + id + "|1|" + std::string(kind); }

// 只投影界面所需字段。更改密码正文时，目录和站点叶页无需重写。
Json projection(const Json& row) {
    Json out=Json::object();
    for (auto name : {"id","kind","title","url","username","parent","order"}) out[name]=row.at(name);
    return out;
}
Entry summary(const Json& row) {
    Entry e;
    e.id=text(row,"id"); e.kind=text(row,"kind"); e.parent=text(row,"parent"); e.title=text(row,"title");
    e.url=text(row,"url"); e.username=text(row,"username"); e.order=row.at("order");
    return e;
}
std::string groupId(const std::string& scope) { return hex(sha256(Bytes(scope.begin(),scope.end()))); }
Json indexRow(const Json& revision,const std::string& hash,const Json& branches) {
    const auto& item=revision.at("item"); const auto& urls=item.at("urls");
    return {{"id",item.at("id")},{"revision",revision.at("id")},{"hash",hash},{"branches",branches},
        {"time",revision.at("time")},{"deviceID",revision.at("deviceID")},{"kind",item.at("kind")},
        {"parent",item.value("parentID",std::string{})},{"title",item.at("title")},{"order",item.at("order")},
        {"url",urls.empty()?std::string{}:urls[0].get<std::string>()},{"username",item.at("fields").value("username",std::string{})},
        {"deleted",revision.at("deleted")}};
}
std::vector<std::string> scopes(bool books,const Json& row) {
    if (row.is_null() || row.at("deleted")==true) return {};
    if (books) {
        std::vector<std::string> result{"d/"+text(row,"parent")};
        if (row.at("kind")=="folder") result.emplace_back("folders");
        return result;
    }
    auto origin=credentialOrigin(text(row,"url"));
    if (row.at("kind")=="login" && !origin.empty()) return {"s/"+origin};
    return {};
}

class Remote final : public RevisionStore {
public:
    Remote(std::shared_ptr<VaultTransport> transport, std::string_view password, bool create,bool recovery=false,const SqlVault* source=nullptr) : dav_(std::move(transport)) {
        check(!(create && recovery), "新建保险库需要设置主密码。");
        auto response = dav_->fetch(manifest);
        if (create) {
            if (response.code==200) throw RemoteVaultExists();
            check(response.code == 404, "远端目录已有保险库或无法访问。");
            salt_=randomBytes(32);
            auto unique = hex(sha256(salt_));
            id_ = unique.substr(0,8)+"-"+unique.substr(8,4)+"-"+unique.substr(12,4)+"-"+unique.substr(16,4)+"-"+unique.substr(20,12);
            key_ = remotePasswordKey(password, salt_);
            root_ = {{"generation",0}, {"name","远程保险库"}, {"pages",Json::object()}, {"lookup",Json::object()}, {"max", {0,0}}};
            if(source) {
                id_=source->identity(); root_["name"]=source->name(); restore(*source);
            } else {
                const auto roots=initialBookmarks(id_);
                save(true,0,roots.get_ref<const Json::array_t&>(),true);
            }
        } else {
            check(response.code == 200, "无法打开远端保险库，请检查地址和访问凭据。");
            auto envelope = wire::decode(response.data);
            id_ = text(envelope, "id");
            bucket(true, id_);
            salt_ = envelope.at("salt").get_binary();
            check(salt_.size()==32,"保险库盐长度无效。");
            const bool candidate = !recovery && recoveryCandidate(password);
            key_ = (candidate || recovery) ? decode64(password) : remotePasswordKey(password, salt_);
            try {
                check(key_.size()==32,"恢复密钥长度无效。");
                try { install(response, envelope); }
                catch (const KeyRejected&) {
                    if (!candidate) throw;
                    // 复用已读取的清单；失败不会重新请求或写入 WebDAV。
                    secureClear(key_.data(),key_.size());
                    key_ = remotePasswordKey(password, salt_);
                    install(response, envelope);
                }
            } catch (...) {
                secureClear(key_.data(),key_.size());
                throw;
            }
        }
        name_ = text(root_, "name");
    }
    ~Remote() override { if (!key_.empty()) secureClear(key_.data(), key_.size()); }
    const std::string& identity() const override { return id_; }
    const std::string& name() const override { return name_; }
    void verifyMasterPassword(std::string_view password) const override { verifyDerivedKey(remotePasswordKey(password,salt_),key_); }
    Bytes recoveryKey() const override { return key_; }
    int64_t generation() const override {
        std::lock_guard lock(mutex_);
        refresh();
        return root_.at("generation").get<int64_t>();
    }
    int64_t maxOrder(bool books) const override {
        std::lock_guard lock(mutex_);
        return root_.at("max").at(books ? 0 : 1).get<int64_t>();
    }
    Json current(bool books) const override {
        std::lock_guard lock(mutex_);
        refresh();
        Json result = Json::array();
        forEach(books, [&](const Json& row) { result.push_back(record(row)); });
        return result;
    }
    Json revision(bool books, std::string_view id) const override {
        std::lock_guard lock(mutex_);
        refresh();
        auto page = pageAt(root_, bucket(books, id));
        return record(page.at(std::string(id)));
    }
    std::vector<Entry> summaries(bool books, bool deleted) const override {
        std::lock_guard lock(mutex_);
        refresh();
        std::vector<Entry> rows;
        forEach(books, [&](const Json& row) {
            if (row.at("deleted") != deleted) return;
            Entry e;
            e.id = text(row,"id"); e.kind = text(row,"kind"); e.parent = text(row,"parent"); e.title = text(row,"title");
            e.url = text(row,"url"); e.username = text(row,"username"); e.order = row.at("order").get<int64_t>(); e.deleted = deleted;
            rows.push_back(std::move(e));
        });
        std::sort(rows.begin(), rows.end(), [](const auto& a, const auto& b) { return std::tie(a.order,a.id) < std::tie(b.order,b.id); });
        return rows;
    }
    std::string putChunk(const std::string& digest,const Bytes& data) override {
        check(!data.empty() && data.size()<=262144 && hex(sha256(data))==digest,"附件块摘要错误。");
        std::lock_guard guard(mutex_);
        verifyConditions();
        return store({{"data",Json::binary(data)}},"chunk/"+digest);
    }
    Bytes getChunk(const std::string& digest,const std::string& ref) const override {
        std::lock_guard guard(mutex_);
        auto value=block(ref,"chunk/"+digest);
        Bytes data=value.at("data").get_binary();
        check(!data.empty() && data.size()<=262144 && hex(sha256(data))==digest,"附件块内容不完整。");
        return data;
    }
    void visitHistory(const Visit& visit) const override {
        std::lock_guard guard(mutex_);
        refresh();
        for(bool books:{true,false}) forEach(books,[&](const Json& row){ visitItem(books,row,visit); });
    }
    // 只在本地库绑定的专用会话中运行。远端版本变化时整次重新规划，不能把旧的获胜指针写回本地。
    bool synchronize(SqlVault& local, SyncProgress& progress, SyncManifest read) {
        check(local.identity()==id_,"该目录属于其他保险库，请更换目录。");
        const auto localVersion=local.generation();
        if(read==SyncManifest::refresh) refresh();
        auto base=manifestGeneration(root_);
        check(base>=progress.remote,"远端版本已回退，请检查同步目录。");
        if(localVersion==progress.local && base==progress.remote) return false;
        auto heads=local.syncHeads();
        sync::Exchange exchange(local,*this);
        for(bool books:{true,false}) forEach(books,[&](const Json& row){
            const auto id=text(row,"id"), remoteHead=text(row,"revision");
            auto found=heads.extract(id);
            check(!found || found.mapped().first==books,"条目的所属库不一致。");
            const auto localHead=found?found.mapped().second:std::string{};
            if(localHead==remoteHead && row.at("branches").empty()) return;
            std::vector<Json> history;
            visitItem(books,row,[&](bool,bool,const Json& rev){ history.push_back(rev); });
            exchange.compare(books,id,localHead,remoteHead,std::move(history));
        });
        for(const auto& [id,head]:heads) exchange.compare(head.first,id,head.second,{},{});
        check(local.generation()==localVersion,"本地保险库有新改动，将重新同步。");
        for(bool books:{true,false}) {
            if(exchange.uploads[books].empty()) continue;
            save(books,base,exchange.uploads[books],false,true);
            ++base;
        }
        check(generation()==base,"远端保险库有新改动，将重新同步。");
        const bool changed=exchange.apply(localVersion);
        // 上传可能推进远端代次。仅确认已交换到的版本，本地沿用起始代次，避免漏掉并发编辑。
        progress={localVersion,base};
        return changed;
    }
    void commit(bool books, int64_t generation, std::span<const Json> rows) override {
        std::lock_guard lock(mutex_);
        save(books, generation, rows, false);
    }
    // 与同步共用严格代次校验，包括 If-Match 失败后的每一次重读。
    void commitPlan(int64_t generation, std::span<const Json> rows) {
        std::lock_guard lock(mutex_);
        save(true, generation, rows, false, true);
    }
    bool confirmed(const UnconfirmedCommit& pending) const override {
        std::lock_guard lock(mutex_);
        return findReceipt(pending);
    }
    std::vector<Entry> site(std::string_view origin) const override {
        if (origin.empty() || credentialOrigin(origin)!=origin) return {};
        return query("s/"+std::string(origin),{},SIZE_MAX);
    }
    std::vector<Entry> directory(std::string_view parent,const PageAfter& after,size_t limit) const override {
        check(limit>0 && limit<=256,"目录页大小无效。");
        return query("d/"+std::string(parent),after,limit);
    }
    std::vector<Entry> folders() const override { return query("folders",{},SIZE_MAX); }
private:
    // previous 是存储链，branches 保留并发写入的分支，备份与同步必须遍历相同的可达集合。
    void visitItem(bool books,const Json& row,const Visit& visit) const {
        std::set<std::string> seen;
        auto pending=row.at("branches").get<std::vector<std::string>>();
        const auto head=text(row,"hash"), id=text(row,"id");
        pending.push_back(head);
        while(!pending.empty()) {
            auto ref=std::move(pending.back()); pending.pop_back();
            if(!seen.insert(ref).second) continue;
            auto value=block(ref,"entry/"+id);
            check(value.at("revision").at("item").at("id")==id,"历史条目标识无效。");
            visit(books,ref==head,value.at("revision"));
            for(const auto& parent:value.at("previous")) pending.push_back(parent.get<std::string>());
        }
    }
    RemoteLookup lookup(Json& roots) const {
        return {roots, [this](const auto& ref,const auto& kind){return block(ref,kind);},
                       [this](const auto& data,const auto& kind){return store(data,kind);}};
    }
    std::vector<Entry> query(const std::string& scope,const PageAfter& after,size_t limit) const {
        std::lock_guard lock(mutex_);
        refresh();
        auto index=lookup(root_.at("lookup"));
        std::vector<Entry> result;
        for (const auto& row:index.query(groupId(scope),after,limit)) result.push_back(summary(row));
        return result;
    }
    // 成功只由已认证的清单历史证明。历史超出核对窗口时保持待确认，重试不会二次发布。
    bool findReceipt(const UnconfirmedCommit& pending) const {
        refresh();
        // 当前清单由会话持有，仅在必要时加载上一代。不能越过提交基线或读取窗口外的第 65 份清单。
        const Json* proof = &root_;
        Json prior;
        auto generation = manifestGeneration(root_);
        for (int i = 0; i < 64 && generation > pending.base; ++i) {
            if (proof->at("operation") == pending.operation) return true;
            if (i == 63 || generation - 1 <= pending.base || !proof->contains("previous")) break;
            prior = block(text(*proof,"previous"), "manifest-history");
            --generation;
            check(manifestGeneration(prior) == generation, "远端清单历史代次不连续。");
            proof = &prior;
        }
        return false;
    }
    // 网络返回的内容地址、认证附加数据和清单身份分别校验，禁止将另一保险库或类型的块移入当前会话。
    Json unpack(const Bytes& bytes, std::string_view kind) const {
        auto clear = decryptAuthenticated(key_, bytes, aad(id_, kind));
        struct Wipe { Bytes& b; ~Wipe() { secureClear(b.data(),b.size()); } } wipe{clear};
        return wire::decode(clear);
    }
    Bytes pack(const Json& value, std::string_view kind) const {
        return encryptAuthenticated(key_, wire::encode(value), aad(id_, kind));
    }
    void install(const ObjectResponse& response, const Json& envelope) const {
        check(response.code == 200 && envelope.at("format") == 3 && envelope.at("epoch") == 1 &&
              text(envelope,"id") == id_ && std::ranges::equal(envelope.at("salt").get_binary(),salt_), "远端保险库身份或密钥代次已变化。");
        auto next = unpack(envelope.at("sealed").get_binary(), "manifest");
        check(next.at("pages").is_object() && next.at("pages").size() <= 512 &&
              next.at("max").is_array() && next.at("max").size() == 2,
              "远端清单结构无效。");
        const auto generation = manifestGeneration(next);
        check(root_.is_null() || generation >= manifestGeneration(root_), "远端版本已回退，请检查同步目录。");
        check(next.contains("lookup") && next.at("lookup").is_object() && next.at("lookup").size()<=256,"远端保险库缺少新版查询索引。");
        root_ = std::move(next);
        tag_ = response.etag;
    }
    void refresh() const {
        auto response = dav_->fetch(manifest, tag_);
        // 没有条件标签时，304 不能证明本地快照仍是服务器上的版本。
        if (response.code == 304 && !tag_.empty()) return;
        check(response.code == 200, "连接已中断，无法核对远端版本。");
        install(response, wire::decode(response.data));
    }
    Json block(const std::string& ref, std::string_view kind) const {
        const bool index=kind.starts_with("lookup/") || kind.starts_with("group/") || kind.starts_with("rows/");
        // 按密文哈希缓存，AAD 在每次解密时重新核验。上限避免浏览大库时让会话常驻所有叶页。
        if(index) if(auto found=indexBytes_.find(ref);found!=indexBytes_.end()) return unpack(found->second,kind);
        auto response = dav_->fetch(ref);
        check(response.code == 200 && objectId(response.data) == ref, "远端对象缺失或摘要错误。");
        auto value=unpack(response.data,kind);
        if(index) {
            if(indexSize_+response.data.size()>8*1024*1024 || indexBytes_.size()>=128) { indexBytes_.clear(); indexSize_=0; }
            indexSize_+=response.data.size(); indexBytes_.emplace(ref,std::move(response.data));
        }
        return value;
    }
    std::string store(const Json& value, std::string_view kind) const {
        auto data = pack(value, kind);
        auto ref = objectId(data);
        auto result = dav_->publish(ref, data);
        if (result.code == 412) {
            auto current = dav_->fetch(ref);
            check(current.code == 200 && current.data == data, "远端同名对象与提交内容不一致。");
        } else check(result.code == 201 || result.code == 204, "远端对象上传失败。");
        return ref;
    }
    Json pageAt(const Json& root, const std::string& slot) const {
        const auto& pages = root.at("pages");
        if (!pages.contains(slot)) return Json::object();
        auto hash = pages.at(slot).get<std::string>();
        auto cached = pages_.find(slot);
        if (cached == pages_.end() || cached->second.first != hash)
            cached = pages_.insert_or_assign(slot, std::make_pair(hash, block(hash,"index/"+slot))).first;
        return cached->second.second;
    }
    template<class F> void forEach(bool books, F consume) const {
        for (const auto& [slot,ref] : root_.at("pages").items()) {
            if (!slot.starts_with(books ? "b/" : "p/")) continue;
            auto page = pageAt(root_, slot);
            for (const auto& row : page) consume(row);
        }
    }
    Json record(const Json& row) const {
        return block(text(row,"hash"), "entry/"+text(row,"id")).at("revision");
    }
    void verifyConditions() {
        if (conditions_) return;
        // 在专用不可变探针上测试服务能否拒绝错误前置条件。即使服务忽略条件，也只收到同一串字节。
        const auto probe = sha256(salt_);
        const auto name = objectId(probe);
        auto first = dav_->publish(name, probe).code;
        check(first == 201 || first == 204 || first == 412, "服务拒绝写入条件探针。");
        check(dav_->publish(name,probe).code == 412, "服务器未阻止覆盖已有文件，无法安全写入。");
        auto status = dav_->publish(name,probe,"\"pbsync-impossible-probe-tag\"").code;
        check(status == 412 || status == 428, "服务器未拒绝过期版本，无法安全写入。");
        conditions_ = true;
    }
    void restore(const SqlVault& source);
    void save(bool books, int64_t base, std::span<const Json> rows, bool creating,bool syncing=false);
    std::shared_ptr<VaultTransport> dav_;
    std::string id_, name_;
    Bytes salt_, key_;
    bool conditions_{};
    mutable size_t indexSize_{};
    mutable std::map<std::string,Bytes> indexBytes_;
    mutable std::string tag_;
    mutable Json root_;
    mutable std::map<std::string,std::pair<std::string,Json>> pages_;
    mutable std::mutex mutex_;
};

// SQL 快照将同一条目的获胜修订放在最后。previous 串联不可变历史块，真正的因果父列表保存在 revision.parents。
void Remote::restore(const SqlVault& source) {
    verifyConditions();
    std::map<std::string,std::string> chunkRefs,versions;
    std::set<std::string> parents;
    std::map<std::string,Json> pages;
    Json next=root_;
    auto index=lookup(next.at("lookup"));
    std::string itemID,tail;
    source.visitHistory([&](bool books,bool winner,const Json& original){
        Json revision=original; auto& item=revision.at("item");
        const auto id=text(item,"id"), rev=text(revision,"id");
        check(itemID.empty() || itemID==id,"备份缺少条目的当前修订。"); itemID=id;
        for(auto& part:item.at("attachments")) {
            auto clear=attachmentBlocks::read(source,part); size_t offset=0;
            for(auto& block:part.at("chunks")) {
                auto digest=text(block,"digest"); size_t size=block.at("size");
                if(!chunkRefs.contains(digest)) {
                    Bytes bytes(clear.begin()+offset,clear.begin()+offset+size);
                    chunkRefs[digest]=putChunk(digest,bytes);
                }
                block["ref"]=chunkRefs.at(digest); offset+=size;
            }
        }
        for(const auto& parent:revision.at("parents")) parents.insert(parent.get<std::string>());
        tail=store({{"revision",revision},{"previous",tail.empty()?Json::array():Json::array({tail})}},"entry/"+id);
        versions.emplace(rev,tail);
        if(!winner) return;
        for(const auto& p:parents) check(versions.contains(p),"备份缺少父修订。");
        Json branches=Json::array();
        for(const auto& [version,ref]:versions) if(version!=rev && !parents.contains(version)) branches.push_back(ref);
        auto row=indexRow(revision,tail,branches);
        auto slot=bucket(books,id);
        pages[slot][id]=row;
        for(const auto& scope:scopes(books,row)) index.change(groupId(scope),projection(row),false);
        auto& max=next.at("max").at(books?0:1); max=std::max(max.get<int64_t>(),item.at("order").get<int64_t>());
        itemID.clear(); versions.clear(); parents.clear(); tail.clear();
    });
    check(itemID.empty() && !pages.empty(),"备份缺少当前条目。");
    for(const auto& [slot,page]:pages) next.at("pages")[slot]=store(page,"index/"+slot);
    index.flush(); next["generation"]=1; next["operation"]=hex(randomBytes(16));
    auto data=wire::encode({{"format",3},{"epoch",1},{"id",id_},{"salt",Json::binary(salt_)},{"sealed",Json::binary(pack(next,"manifest"))}});
    ObjectResponse response;
    try { response=dav_->publish(manifest,data); }
    catch(const Fault&) {
        auto checkBack=dav_->fetch(manifest);
        if(checkBack.code!=200 || checkBack.data!=data) throw Fault("恢复清单回执未确认，请重新连接目标核对。");
        response=std::move(checkBack);
        response.code=201;
    }
    check(response.code==201 || response.code==204,"目标目录已有保险库或恢复未发布。");
    root_=std::move(next);
    tag_=std::move(response.etag);
}

void Remote::save(bool books, int64_t base, std::span<const Json> rows, bool creating,bool syncing) {
    if (rows.empty()) return;
    verifyConditions();
    // 每次提交保留前一清单的不可变密文。客户端能据此核对丢失的提交回执和找回并发分支。
    for (int attempt=0; attempt<4; ++attempt) {
        if (!creating) {
            refresh();
            check(!syncing || root_.at("generation")==base,"远端保险库有新改动，将重新同步。");
            check(!tag_.empty(), "服务未提供强 ETag，此保险库只读。");
        }
        auto next = root_;
        auto index=lookup(next.at("lookup"));
        std::map<std::string,Json> changed;
        for (const auto& revision : rows) {
            const auto& item = revision.at("item");
            const auto id = text(item,"id"), slot = bucket(books,id);
            if (!changed.contains(slot)) changed.emplace(slot, pageAt(next, slot));
            auto& page = changed.at(slot);
            auto old = page.find(id);
            const auto& parents = revision.at("parents");
            const auto rev = text(revision,"id");
            if (old != page.end() && old->at("revision") == rev) continue;
            Json history = Json::array();
            if (old != page.end()) history.push_back(old->at("hash"));
            auto hash = store({{"revision",revision},{"previous",history}}, "entry/"+id);
            const bool concurrent = old != page.end() && (parents.empty() || parents[0] != old->at("revision"));
            if (!concurrent && old == page.end()) check(parents.empty(), "远端条目的父版本缺失。");
            if (concurrent) {
                // 保留双方的版本引用，逻辑时钟相同时按设备 ID、修订 ID 决出一致的显示顺序。
                if (sync::priority(revision) < sync::priority(*old,"revision")) {
                    (*old)["branches"].push_back(hash);
                    continue;
                }
            }
            Json branches = old == page.end() ? Json::array() : old->at("branches");
            if (concurrent) branches.push_back(old->at("hash"));
            Json prior = old==page.end() ? Json(nullptr) : *old;
            page[id]=indexRow(revision,hash,branches);
            const auto& replacement=page.at(id);
            if (prior.is_null() || prior.at("deleted")!=replacement.at("deleted") || projection(prior)!=projection(replacement)) {
                for (const auto& scope:scopes(books,prior)) index.change(groupId(scope),projection(prior),true);
                for (const auto& scope:scopes(books,replacement)) index.change(groupId(scope),projection(replacement),false);
            }
            auto& maximum = next.at("max").at(books ? 0 : 1);
            maximum = std::max(maximum.get<int64_t>(),item.at("order").get<int64_t>());
        }
        for (const auto& [slot,page] : changed) next.at("pages")[slot] = store(page, "index/"+slot);
        index.flush();
        const auto seq = root_.at("generation").get<int64_t>();
        check(seq >= base && seq < INT64_MAX, "远端版本已回退或超限。");
        next["generation"] = seq+1;
        next["operation"] = rows.back().at("id");
        if (!creating) next["previous"] = store(root_,"manifest-history");
        auto data = wire::encode({{"format",3},{"epoch",1},{"id",id_},{"salt",Json::binary(salt_)},
                                  {"sealed",Json::binary(pack(next,"manifest"))}});
        ObjectResponse result;
        try { result = dav_->publish(manifest,data,tag_); }
        catch (const Fault&) {
            // 仅凭断线无法判定发布失败。从当前清单沿不可变历史核对操作 ID，不以旧草稿盲目覆盖。
            UnconfirmedCommit pending(text(next, "operation"), seq);
            try { if (findReceipt(pending)) return; }
            catch (const std::exception&) {}
            throw pending;
        }
        if (result.code==412) {
            if (creating) throw RemoteVaultExists();
            continue;
        }
        check(result.code == 201 || result.code == 204, "清单发布失败，远端修改尚未确认。");
        root_ = std::move(next);
        // 传输层只交付强标签。服务器未提供标签时保留空值，下次必须完整读取清单。
        tag_ = std::move(result.etag);
        return;
    }
    throw Fault("远端正在被持续修改，请稍后重试。");
}
}
std::shared_ptr<RevisionStore> openRemoteVault(std::shared_ptr<VaultTransport> transport, std::string_view password, bool create, bool recovery) {
    return std::make_shared<Remote>(std::move(transport), password, create, recovery);
}
std::shared_ptr<RevisionStore> restoreRemoteVault(std::shared_ptr<VaultTransport> target,std::string_view password,const SqlVault& source) {
    return std::make_shared<Remote>(std::move(target),password,true,false,&source);
}
void commitBookmarkPlan(RevisionStore& store, int64_t generation, std::span<const Json> rows) {
    if(auto peer=dynamic_cast<Remote*>(&store)) peer->commitPlan(generation,rows);
    else store.commit(true,generation,rows);
}
bool synchronizeVault(SqlVault& local,RevisionStore& remote,SyncProgress& progress,SyncManifest read) {
    auto peer=dynamic_cast<Remote*>(&remote);
    check(peer!=nullptr,"同步目标必须是远端保险库。");
    return peer->synchronize(local,progress,read);
}

}
