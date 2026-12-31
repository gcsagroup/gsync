// SQLCipher 本地文件实现。SQLite 负责崩溃恢复和页面级写入，密钥和口令不会进入 SQL 文本或日志。
#include "sql_vault.hpp"
#include "attachment_blocks.hpp"
#include "vault_wire.hpp"
#include "bookmark_roots.hpp"
#include "vault_platform.hpp"
#include "sqlite3.h"
#include <array>
#include <fstream>

namespace pb {
namespace {
constexpr int applicationId = 0x50425332;
constexpr size_t saltSize = 16;
constexpr size_t keySize = 32;
// SQLCipher 在凭据无法验证时也会返回 NOTADB，单凭此返回值不能判断文件状态。
constexpr char unlockRejected[] = "无法解锁，请核对主密码或恢复密钥。";

void requireSql(bool condition, const char* message) {
    if (!condition) throw Fault(message);
}
template<class T> struct Clean {
    T& data;
    ~Clean() { if (!data.empty()) secureClear(data.data(), data.size()); }
};

void execute(sqlite3* db, const char* sql) {
    requireSql(sqlite3_exec(db, sql, nullptr, nullptr, nullptr) == SQLITE_OK, "保险库事务失败，请检查文件权限、可用空间和锁状态。");
}
class Statement {
    sqlite3_stmt* s_{};
public:
    Statement(sqlite3* db, const char* sql) {
        const int rc = sqlite3_prepare_v2(db, sql, -1, &s_, nullptr);
        if (rc == SQLITE_NOTADB) throw KeyRejected(unlockRejected);
        requireSql(rc == SQLITE_OK, "无法读取保险库结构。");
    }
    Statement(const Statement&) = delete;
    ~Statement() { sqlite3_finalize(s_); }
    void bind(int n, std::string_view text) {
        requireSql(sqlite3_bind_text64(s_, n, text.empty() ? "" : text.data(), text.size(), SQLITE_TRANSIENT, SQLITE_UTF8) == SQLITE_OK,
                   "无法绑定保险库字段。");
    }
    void bind(int n, const Bytes& data) {
        requireSql(sqlite3_bind_blob64(s_, n, data.data(), data.size(), SQLITE_TRANSIENT) == SQLITE_OK, "无法绑定版本内容。");
    }
    void bind(int n, int64_t value) {
        requireSql(sqlite3_bind_int64(s_, n, value) == SQLITE_OK, "无法绑定索引。");
    }
    bool row() {
        int rc = sqlite3_step(s_);
        if (rc == SQLITE_NOTADB) throw KeyRejected(unlockRejected);
        requireSql(rc == SQLITE_ROW || rc == SQLITE_DONE, "保险库读写失败，当前修改尚未提交。");
        return rc == SQLITE_ROW;
    }
    void reset() { sqlite3_reset(s_); sqlite3_clear_bindings(s_); }
    std::string text(int n) const {
        auto p = sqlite3_column_text(s_, n);
        return p ? std::string(reinterpret_cast<const char*>(p), sqlite3_column_bytes(s_, n)) : std::string{};
    }
    int64_t number(int n) const { return sqlite3_column_int64(s_, n); }
    Bytes blob(int n) const {
        const auto* p=static_cast<const unsigned char*>(sqlite3_column_blob(s_,n));
        const int size=sqlite3_column_bytes(s_,n);
        requireSql(p && size>0 && size<=262144,"附件块长度异常。");
        return Bytes(p,p+size);
    }
    Json data(int n) const {
        auto p = static_cast<const unsigned char*>(sqlite3_column_blob(s_, n));
        auto len = sqlite3_column_bytes(s_, n);
        requireSql(p && len > 0, "保险库版本内容缺失。");
        return wire::decode({p, static_cast<size_t>(len)});
    }
};

constexpr auto writeItemSQL=R"sql(INSERT INTO items(id,revision,bookmarks,kind,parent,position,deleted,title,url,username,origin)
            VALUES(?,?,?,?,?,?,?,?,?,?,?) ON CONFLICT(id) DO UPDATE SET revision=excluded.revision,origin=excluded.origin,
            parent=excluded.parent,position=excluded.position,deleted=excluded.deleted,title=excluded.title,
            url=excluded.url,username=excluded.username)sql";
void writeItem(Statement& current,bool bookmarks,const Json& revision) {
    const auto& item=revision.at("item");
    const auto id=item.at("id").get<std::string>(), version=revision.at("id").get<std::string>();
    current.bind(1, id); current.bind(2, version); current.bind(3, bookmarks);
    current.bind(4, item.at("kind").get_ref<const std::string&>());
    auto parent = item.find("parentID");
    current.bind(5, parent != item.end() && parent->is_string() ? parent->get<std::string>() : std::string{});
    current.bind(6, item.at("order").get<int64_t>());
    current.bind(7, revision.at("deleted").get<bool>());
    current.bind(8, item.at("title").get_ref<const std::string&>());
    const auto& urls = item.at("urls");
    auto url = urls.empty() ? std::string{} : urls[0].get<std::string>();
    current.bind(9, url);
    current.bind(10, item.at("fields").value("username", std::string{}));
    current.bind(11, bookmarks ? std::string{} : credentialOrigin(url));
    current.row(); current.reset();
}

std::vector<Entry> indexRows(Statement& q, bool deleted = false) {
    std::vector<Entry> rows;
    while (q.row()) {
        Entry row;
        row.id = q.text(0); row.kind = q.text(1); row.parent = q.text(2); row.order = q.number(3);
        row.title = q.text(4); row.url = q.text(5); row.username = q.text(6); row.deleted = deleted;
        rows.push_back(std::move(row));
    }
    return rows;
}

std::string hexBytes(const Bytes& bytes) {
    static constexpr char hex[] = "0123456789abcdef";
    std::string out(bytes.size() * 2, '0');
    for (size_t i = 0; i < bytes.size(); ++i) {
        out[2*i] = hex[bytes[i] >> 4];
        out[2*i+1] = hex[bytes[i] & 15];
    }
    return out;
}
// 使用 SQLCipher 4 标准参数。随机盐保存在文件头，恢复材料是单个保险库的派生密钥。

}

SqlVault::~SqlVault() {
    if (db_) sqlite3_close_v2(db_);
    if (!key_.empty()) secureClear(key_.data(), key_.size());
}

void SqlVault::connect(const Path& file, const Bytes& key, const Bytes& salt, bool create) {
    requireSql(key.size() == keySize && salt.size() == saltSize, "保险库密钥无效。");
    auto path = pathUTF8(std::filesystem::absolute(file));
    auto flags = SQLITE_OPEN_READWRITE | SQLITE_OPEN_FULLMUTEX;
    requireSql(sqlite3_open_v2(path.c_str(), &db_, flags, nullptr) == SQLITE_OK, "无法打开所选保险库文件。");
    auto raw = hexBytes(key);
    Clean wipeRaw{raw};
    std::string spec;
    spec.reserve(99);
    spec.append("x'").append(raw).append(hexBytes(salt)).append("'");
    Clean wipeSpec{spec};
    requireSql(sqlite3_key(db_, spec.data(), static_cast<int>(spec.size())) == SQLITE_OK, "设置保险库密钥失败。");
    sqlite3_busy_timeout(db_, 3000);
    execute(db_, "PRAGMA trusted_schema=OFF; PRAGMA temp_store=MEMORY; PRAGMA foreign_keys=ON;");
    if (!create) {
        Statement format(db_, "PRAGMA application_id");
        Statement version(db_, "PRAGMA user_version");
        requireSql(format.row() && format.number(0) == applicationId && version.row() && version.number(0) == 3,
                   "此文件的保险库格式或版本暂不支持。");
    }
    key_ = key;
    salt_ = salt;
    file_ = file;
}

void SqlVault::verifyMasterPassword(std::string_view password) const {
    verifyDerivedKey(passwordKey(password,salt_),key_);
}

bool SqlVault::hasFileSuffix(const Path& file) {
    auto ext = file.extension().u8string();
    for (auto &c : ext)
        if (c >= u8'A' && c <= u8'Z') c += u8'a' - u8'A';
    return ext == u8".gsync";
}

std::shared_ptr<SqlVault> SqlVault::unlock(const Path& file, std::string_view credential) {
    if (recoveryCandidate(credential)) {
        try { return open(file, credential, true); }
        catch (const KeyRejected&) { /* 同形主密码仍按原文派生。 */ }
    }
    return open(file, credential);
}

std::shared_ptr<SqlVault> SqlVault::open(const Path& file, std::string_view password, bool recovery) {
    requireSql(hasFileSuffix(file), "请选择 Gsync 保险库文件。");
    return openFile(file, password, recovery);
}

Bytes SqlVault::readFileSalt(const Path& file) {
    Bytes salt(saltSize);
    std::ifstream input(file, std::ios::binary);
    requireSql(bool(input.read(reinterpret_cast<char*>(salt.data()), salt.size())), "保险库文件不存在或不完整。");
    return salt;
}

std::shared_ptr<SqlVault> SqlVault::openFile(const Path& file, std::string_view password, bool recovery) {
    auto salt = readFileSalt(file);
    auto key = recovery ? decode64(password) : passwordKey(password, salt);
    Clean wipe{key};
    std::shared_ptr<SqlVault> vault(new SqlVault);
    vault->connect(file, key, salt, false);
    Statement meta(vault->db_, "SELECT identity,name FROM vault_info WHERE singleton=1");
    requireSql(meta.row(), "保险库缺少身份信息。");
    vault->identity_ = meta.text(0);
    vault->name_ = meta.text(1);
    return vault;
}

std::shared_ptr<SqlVault> SqlVault::create(const Path& file, std::string_view password) {
    requireSql(hasFileSuffix(file), "请使用默认的保险库文件类型。");
    return createFile(file, password);
}

std::shared_ptr<SqlVault> SqlVault::createFile(const Path& file, std::string_view password) {
    auto salt = randomBytes(saltSize);
    auto key = passwordKey(password, salt);
    Clean wipe{key};
    auto scratch = file.parent_path() / (".pbsync-" + hexBytes(randomBytes(16)) + ".tmp");
    reserveNew(scratch);
    try {
        // 在同目录初始化完整文件并关闭 SQLite，然后以不覆盖方式原子发布；已有库永不被截断。
        {
            SqlVault staged;
            staged.connect(scratch, key, salt, true);
            execute(staged.db_, "BEGIN IMMEDIATE");
            execute(staged.db_,
#ifdef __APPLE__
                appleSchema()
#else
#include "sql_vault_schema.hpp"
#endif
            );
            Statement meta(staged.db_, "INSERT INTO vault_info(singleton,identity,name) VALUES(1,?,?)");
            auto uuid = randomBytes(16);
            uuid[6] = (uuid[6] & 15) | 64;
            uuid[8] = (uuid[8] & 63) | 128;
            auto hex = hexBytes(uuid);
            auto identity = hex.substr(0,8) + "-" + hex.substr(8,4) + "-" + hex.substr(12,4) + "-" +
                            hex.substr(16,4) + "-" + hex.substr(20);
            meta.bind(1, identity);
            meta.bind(2, pathUTF8(file.stem()));
            meta.row();
            execute(staged.db_, "COMMIT");
            const auto roots = initialBookmarks(identity);
            staged.commit(true, 0, roots.get_ref<const Json::array_t&>());
        }
        if (!publishFile(scratch,file,false)) {
            // 不覆盖的原子发布决定是否创建成功。失败后才检查目录项，以便提示改名或改选位置。
            std::error_code error;
            if (std::filesystem::exists(std::filesystem::symlink_status(file,error)))
                throw Fault("目标已存在，请更换文件名或保存位置。");
            throw Fault("无法保存保险库，请检查目录权限和可用空间。");
        }
    } catch (...) {
        std::error_code ignored; std::filesystem::remove(scratch,ignored);
        throw;
    }
    auto material = base64(key);
    Clean wipeMaterial{material};
    return openFile(file, material, true);
}

Json SqlVault::current(bool bookmarks) const {
    std::lock_guard guard(mutex_);
    Statement q(db_, "SELECT body FROM items JOIN versions ON items.revision=versions.revision WHERE bookmarks=?");
    q.bind(1, bookmarks);
    Json rows = Json::array();
    while (q.row()) rows.push_back(q.data(0));
    return rows;
}

int64_t SqlVault::generation() const {
    std::lock_guard guard(mutex_);
    Statement q(db_, "SELECT generation FROM vault_info WHERE singleton=1");
    requireSql(q.row(), "保险库版本信息缺失。");
    return q.number(0);
}

int64_t SqlVault::maxOrder(bool bookmarks) const {
    std::lock_guard guard(mutex_);
    Statement q(db_, "SELECT coalesce(max(position),0) FROM items WHERE bookmarks=?");
    q.bind(1, bookmarks);
    requireSql(q.row(), "无法读取条目顺序。");
    return q.number(0);
}

Json SqlVault::revision(bool bookmarks, std::string_view id) const {
    std::lock_guard guard(mutex_);
    Statement q(db_, "SELECT body FROM items JOIN versions ON items.revision=versions.revision WHERE id=? AND bookmarks=?");
    q.bind(1, id);
    q.bind(2, bookmarks);
    requireSql(q.row(), "条目不存在。");
    return q.data(0);
}

std::vector<Entry> SqlVault::summaries(bool bookmarks, bool deleted) const {
    std::lock_guard guard(mutex_);
    Statement q(db_, "SELECT id,kind,parent,position,title,url,username FROM items WHERE bookmarks=? AND deleted=? ORDER BY position,id");
    q.bind(1, bookmarks);
    q.bind(2, deleted);
    return indexRows(q, deleted);
}

// SQL 的复合范围直接命中 children，翻到后页不必跳过前面已经显示的行。
std::vector<Entry> SqlVault::directory(std::string_view parent, const PageAfter& after, size_t limit) const {
    requireSql(limit > 0 && limit <= 256, "目录页大小无效。");
    std::lock_guard guard(mutex_);
    Statement q(db_, "SELECT id,kind,parent,position,title,url,username FROM items WHERE bookmarks=1 AND deleted=0 AND parent=? AND (position,id)>(?,?) ORDER BY position,id LIMIT ?");
    q.bind(1,parent); q.bind(2,after.order); q.bind(3,after.id); q.bind(4,static_cast<int64_t>(limit));
    return indexRows(q);
}

std::vector<Entry> SqlVault::folders() const {
    std::lock_guard guard(mutex_);
    Statement q(db_, "SELECT id,kind,parent,position,title,url,username FROM items WHERE bookmarks=1 AND deleted=0 AND kind='folder' ORDER BY position,id");
    return indexRows(q);
}

std::vector<Entry> SqlVault::site(std::string_view origin) const {
    // 未设置网址或无法解析的条目共用空索引键。与远端一致，仅允许规范的 HTTPS 来源参与查询。
    if (origin.empty() || credentialOrigin(origin) != origin) return {};
    std::lock_guard guard(mutex_);
    Statement q(db_, "SELECT id,title,username FROM items WHERE bookmarks=0 AND deleted=0 AND origin=? AND kind='login' ORDER BY id");
    q.bind(1,origin);
    std::vector<Entry> rows;
    while(q.row()) {
        Entry row{};
        row.id=q.text(0); row.title=q.text(1); row.username=q.text(2);
        rows.push_back(std::move(row));
    }
    return rows;
}

std::string SqlVault::putChunk(const std::string& digest,const Bytes& data) {
    requireSql(!data.empty() && data.size()<=262144 && hexBytes(sha256(data))==digest,"附件块摘要错误。");
    std::lock_guard guard(mutex_);
    Statement put(db_,"INSERT INTO chunks(digest,data) VALUES(?,?) ON CONFLICT(digest) DO NOTHING");
    put.bind(1,digest); put.bind(2,data); put.row();
    return digest;
}
Bytes SqlVault::getChunk(const std::string& digest,const std::string&) const {
    std::lock_guard guard(mutex_);
    Statement get(db_,"SELECT data FROM chunks WHERE digest=?");
    get.bind(1,digest);
    requireSql(get.row(),"附件块缺失。");
    auto data=get.blob(0);
    requireSql(hexBytes(sha256(data))==digest,"附件块摘要错误。");
    return data;
}
void SqlVault::visitHistory(const Visit& visit) const {
    std::lock_guard guard(mutex_);
    // 同次快照按条目输出、当前修订最后输出，恢复可流式重建各条目的版本链。
    execute(db_,"BEGIN");
    try {
        Statement orphan(db_,"SELECT 1 FROM versions v LEFT JOIN items i ON v.item=i.id WHERE i.id IS NULL LIMIT 1");
        Statement invalid(db_,"PRAGMA foreign_key_check");
        requireSql(!orphan.row() && !invalid.row(),"源保险库的当前修订索引不完整。");
        Statement q(db_,"SELECT bookmarks,versions.revision=items.revision,body,versions.item,versions.revision FROM versions "
            "JOIN items ON versions.item=items.id ORDER BY versions.item,2,versions.revision");
        while(q.row()) {
            auto value=q.data(2);
            requireSql(value.at("id")==q.text(4) && value.at("item").at("id")==q.text(3),"修订与索引标识不一致。");
            visit(q.number(0)!=0,q.number(1)!=0,value);
        }
        execute(db_,"COMMIT");
    } catch(...) { sqlite3_exec(db_,"ROLLBACK",nullptr,nullptr,nullptr); throw; }
}

SqlVault::Heads SqlVault::syncHeads() const {
    std::lock_guard guard(mutex_);
    Statement items(db_,"SELECT id,bookmarks,revision FROM items");
    Heads heads;
    while(items.row()) heads.emplace(items.text(0),std::make_pair(items.number(1)!=0,items.text(2)));
    return heads;
}

std::vector<Json> SqlVault::itemHistory(const std::string& item) const {
    std::lock_guard guard(mutex_);
    Statement versions(db_,"SELECT revision,body FROM versions WHERE item=?");
    versions.bind(1,item);
    std::vector<Json> result;
    while(versions.row()) {
        auto row=versions.data(1);
        requireSql(row.at("id")==versions.text(0) && row.at("item").at("id")==item,"修订与索引标识不一致。");
        result.push_back(std::move(row));
    }
    return result;
}

void SqlVault::importRevisions(int64_t expected,const std::vector<Json>& missing,const Heads& winners) {
    if(missing.empty() && winners.empty()) return;
    std::lock_guard guard(mutex_);
    execute(db_,"BEGIN IMMEDIATE");
    try {
        Statement advance(db_,"UPDATE vault_info SET generation=generation+1 WHERE singleton=1 AND generation=?");
        advance.bind(1,expected); advance.row();
        requireSql(sqlite3_changes(db_)==1,"本地保险库有新改动，将重新同步。");
        Statement insert(db_,"INSERT INTO versions(revision,item,body) VALUES(?,?,?)");
        for(const auto& row:missing) {
            auto body=wire::encode(row); Clean wipe{body};
            insert.bind(1,row.at("id").get_ref<const std::string&>());
            insert.bind(2,row.at("item").at("id").get_ref<const std::string&>());
            insert.bind(3,body); insert.row(); insert.reset();
        }
        Statement find(db_,"SELECT body FROM versions WHERE item=? AND revision=?");
        Statement current(db_,writeItemSQL);
        for(const auto& [id,head]:winners) {
            find.bind(1,id); find.bind(2,head.second);
            requireSql(find.row(),"缺少同步条目的当前修订。");
            writeItem(current,head.first,find.data(0));
            find.reset();
        }
        execute(db_,"COMMIT");
    } catch(...) {
        sqlite3_exec(db_,"ROLLBACK",nullptr,nullptr,nullptr);
        throw;
    }
}

void SqlVault::backup(const RevisionStore& source,const Path& file,std::string_view password,bool replace) {
    requireSql(hasFileSuffix(file), "请使用默认的备份文件类型。");
    if(auto local=dynamic_cast<const SqlVault*>(&source); local && std::filesystem::exists(file) &&
       std::filesystem::equivalent(local->file_,file)) throw Fault("备份目标与已打开的保险库相同。");
    const auto temp=file.parent_path()/(".pbsync-backup-"+hexBytes(randomBytes(16))+".tmp");
    // create 使用独占创建。所有中间结果均已加密，目标路径直到完整回读验证后才可改变。
    auto stage=createFile(temp,password);
    try {
        execute(stage->db_,"BEGIN IMMEDIATE; PRAGMA defer_foreign_keys=ON; DELETE FROM items; DELETE FROM versions;");
        std::map<std::string,std::string> needed;
        {
            Statement history(stage->db_,"INSERT INTO versions(revision,item,body) VALUES(?,?,?)");
            Statement current(stage->db_,writeItemSQL);
            Statement identity(stage->db_,"UPDATE vault_info SET identity=?,name=?,generation=1 WHERE singleton=1");
            identity.bind(1,source.identity()); identity.bind(2,source.name()); identity.row();
            source.visitHistory([&](bool books,bool winner,const Json& row){
                const auto& item=row.at("item");
                auto body=wire::encode(row); Clean wipe{body};
                history.bind(1,row.at("id").get_ref<const std::string&>()); history.bind(2,item.at("id").get_ref<const std::string&>());
                history.bind(3,body); history.row(); history.reset();
                if(winner) writeItem(current,books,row);
                for(const auto& part:item.at("attachments"))
                    for(const auto& block:part.at("chunks")) needed.emplace(block.at("digest"),block.at("ref"));
            });
        }
        for(const auto& [digest,ref]:needed) stage->putChunk(digest,source.getChunk(digest,ref));
        execute(stage->db_,"COMMIT");
        stage.reset();
        {
            auto verified=openFile(temp,password,false);
            Statement integrity(verified->db_,"PRAGMA integrity_check");
            requireSql(integrity.row() && integrity.text(0)=="ok" && !integrity.row(),"备份数据库完整性检查失败。");
            Statement dangling(verified->db_,"SELECT 1 FROM versions v LEFT JOIN items i ON i.id=v.item WHERE i.id IS NULL LIMIT 1");
            requireSql(!dangling.row(),"备份缺少当前修订。");
            // 验证每个保留的父版本和附件整件摘要。直接在同一连接读块，无需再保存附件副本。
            Statement revisions(verified->db_,"SELECT item,body FROM versions");
            Statement parent(verified->db_,"SELECT item FROM versions WHERE revision=?");
            std::set<std::string> checkedAttachments;
            while(revisions.row()) {
                auto row=revisions.data(1);
                for(const auto& id:row.at("parents")) {
                    parent.bind(1,id.get_ref<const std::string&>());
                    requireSql(parent.row() && parent.text(0)==revisions.text(0),"备份的父修订缺失。");
                    parent.reset();
                }
                for(const auto& part:row.at("item").at("attachments")) {
                    // 摘要相同的附件如具有不同的块清单，仍要独立核对该清单。
                    auto fingerprint=attachmentBlocks::hash(wire::encode(part));
                    if(checkedAttachments.insert(fingerprint).second) (void)attachmentBlocks::read(*verified,part);
                }
            }
        }
        requireSql(publishFile(temp,file,replace),
                   "无法发布已验证的备份，请检查目标路径。");
    } catch(...) {
        stage.reset();
        std::error_code ignored; std::filesystem::remove(temp,ignored);
        throw;
    }
}

void SqlVault::commit(bool bookmarks, int64_t generation, std::span<const Json> revisions) {
    if (revisions.empty()) return;
    std::lock_guard guard(mutex_);
    execute(db_, "BEGIN IMMEDIATE");
    try {
        Statement advance(db_, "UPDATE vault_info SET generation=generation+1 WHERE singleton=1 AND generation=?");
        advance.bind(1, generation);
        advance.row();
        requireSql(sqlite3_changes(db_) == 1, "保险库已被修改，请刷新后重试。");
        Statement previous(db_, "SELECT revision,bookmarks FROM items WHERE id=?");
        Statement history(db_, "INSERT INTO versions(revision,item,body) VALUES(?,?,?)");
        Statement current(db_,writeItemSQL);
        for (const auto& revision : revisions) {
            const auto& item = revision.at("item");
            auto id = item.at("id").get<std::string>();
            auto version = revision.at("id").get<std::string>();
            previous.bind(1, id);
            const auto& parents = revision.at("parents");
            bool exists = previous.row();
            requireSql(exists ? parents.size() == 1 && previous.text(0) == parents[0].get_ref<const std::string&>() && previous.number(1) == bookmarks
                              : parents.empty(), "条目已被修改，请重新打开后再保存。");
            previous.reset();
            auto encoded = wire::encode(revision);
            Clean wipe{encoded};
            history.bind(1, version); history.bind(2, id); history.bind(3, encoded); history.row(); history.reset();
            writeItem(current, bookmarks, revision);
        }
        execute(db_, "COMMIT");
    } catch (...) {
        sqlite3_exec(db_, "ROLLBACK", nullptr, nullptr, nullptr);
        throw;
    }
}
}
