// SQLCipher 本地文件实现。SQLite 负责崩溃恢复和页面级写入，密钥和口令不会进入 SQL 文本或日志。
#include "sql_vault.hpp"
#include "vault_wire.hpp"
#include "browser_credentials.hpp"
#include <windows.h>
#include <bcrypt.h>
#include "sqlite3.h"
#include <array>
#include <fstream>

namespace pb {
namespace {
constexpr int applicationId = 0x50425332;
constexpr size_t saltSize = 16;
constexpr size_t keySize = 32;

void requireSql(bool condition, const char* message) {
    if (!condition) throw Fault(message);
}
template<class T> struct Clean {
    T& data;
    ~Clean() { if (!data.empty()) SecureZeroMemory(data.data(), data.size()); }
};

void execute(sqlite3* db, const char* sql) {
    requireSql(sqlite3_exec(db, sql, nullptr, nullptr, nullptr) == SQLITE_OK, "保险库事务失败，请检查文件权限、可用空间和锁状态。");
}
class Statement {
    sqlite3_stmt* s_{};
public:
    Statement(sqlite3* db, const char* sql) {
        requireSql(sqlite3_prepare_v2(db, sql, -1, &s_, nullptr) == SQLITE_OK, "无法读取保险库结构。");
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
        requireSql(rc == SQLITE_ROW || rc == SQLITE_DONE, "保险库读写失败，当前修改尚未提交。");
        return rc == SQLITE_ROW;
    }
    void reset() { sqlite3_reset(s_); sqlite3_clear_bindings(s_); }
    std::string text(int n) const {
        auto p = sqlite3_column_text(s_, n);
        return p ? std::string(reinterpret_cast<const char*>(p), sqlite3_column_bytes(s_, n)) : std::string{};
    }
    int64_t number(int n) const { return sqlite3_column_int64(s_, n); }
    Json data(int n) const {
        auto p = static_cast<const unsigned char*>(sqlite3_column_blob(s_, n));
        auto len = sqlite3_column_bytes(s_, n);
        requireSql(p && len > 0, "保险库版本内容缺失。");
        return wire::decode({p, static_cast<size_t>(len)});
    }
};

Bytes randomBytes(size_t length) {
    Bytes out(length);
    requireSql(BCryptGenRandom(nullptr, out.data(), static_cast<ULONG>(out.size()), BCRYPT_USE_SYSTEM_PREFERRED_RNG) >= 0,
               "系统随机数不可用。");
    return out;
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
Bytes passwordKey(std::string_view password, const Bytes& salt) {
    requireSql(!password.empty() && password.size() <= 65536, "请输入有效的保险库主密码。");
    BCRYPT_ALG_HANDLE provider{};
    requireSql(BCryptOpenAlgorithmProvider(&provider, BCRYPT_SHA512_ALGORITHM, nullptr, BCRYPT_ALG_HANDLE_HMAC_FLAG) >= 0,
               "系统密钥派生不可用。");
    Bytes out(keySize);
    auto status = BCryptDeriveKeyPBKDF2(provider, reinterpret_cast<PUCHAR>(const_cast<char*>(password.data())),
        static_cast<ULONG>(password.size()), const_cast<PUCHAR>(salt.data()), static_cast<ULONG>(salt.size()),
        256000, out.data(), static_cast<ULONG>(out.size()), 0);
    BCryptCloseAlgorithmProvider(provider, 0);
    requireSql(status >= 0, "无法派生保险库密钥。");
    return out;
}
}

SqlVault::~SqlVault() {
    if (db_) sqlite3_close_v2(db_);
    if (!key_.empty()) SecureZeroMemory(key_.data(), key_.size());
}

void SqlVault::connect(const Path& file, const Bytes& key, const Bytes& salt, bool create) {
    requireSql(key.size() == keySize && salt.size() == saltSize, "保险库密钥无效。");
    auto path = utf8(std::filesystem::absolute(file).wstring());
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
        requireSql(format.row() && format.number(0) == applicationId && version.row() && version.number(0) == 2,
                   "主密码错误、保险库已损坏或版本不受支持。");
    }
    key_ = key;
}

std::shared_ptr<SqlVault> SqlVault::open(const Path& file, std::string_view password, bool recovery) {
    Bytes salt(saltSize);
    std::ifstream input(file, std::ios::binary);
    requireSql(bool(input.read(reinterpret_cast<char*>(salt.data()), salt.size())), "保险库文件不存在或不完整。");
    input.close();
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
    auto salt = randomBytes(saltSize);
    auto key = passwordKey(password, salt);
    Clean wipe{key};
    auto scratch = file.parent_path() / wide(".pbsync-" + hexBytes(randomBytes(16)) + ".tmp");
    HANDLE reserved = CreateFileW(scratch.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    requireSql(reserved != INVALID_HANDLE_VALUE, "无法在所选目录创建保险库。");
    CloseHandle(reserved);
    try {
        // 在同目录初始化完整文件并关闭 SQLite，然后以不覆盖方式原子发布；已有库永不被截断。
        {
            SqlVault staged;
            staged.connect(scratch, key, salt, true);
            execute(staged.db_, "BEGIN IMMEDIATE");
            execute(staged.db_,
#include "sql_vault_schema.hpp"
            );
            Statement meta(staged.db_, "INSERT INTO vault_info(singleton,identity,name) VALUES(1,?,?)");
            auto uuid = randomBytes(16);
            uuid[6] = (uuid[6] & 15) | 64;
            uuid[8] = (uuid[8] & 63) | 128;
            auto hex = hexBytes(uuid);
            auto identity = hex.substr(0,8) + "-" + hex.substr(8,4) + "-" + hex.substr(12,4) + "-" +
                            hex.substr(16,4) + "-" + hex.substr(20);
            meta.bind(1, identity);
            meta.bind(2, utf8(file.stem().wstring()));
            meta.row();
            execute(staged.db_, "COMMIT");
            const auto roots = Vault::initialBookmarks(identity);
            staged.commit(true, 0, roots.get_ref<const Json::array_t&>());
        }
        requireSql(MoveFileExW(scratch.c_str(), file.c_str(), MOVEFILE_WRITE_THROUGH) != 0,
                   "创建保险库失败，目标可能已存在。");
    } catch (...) {
        DeleteFileW(scratch.c_str());
        throw;
    }
    auto material = base64(key);
    Clean wipeMaterial{material};
    return open(file, material, true);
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
    std::vector<Entry> rows;
    while (q.row()) {
        Entry row;
        row.id = q.text(0); row.kind = q.text(1); row.parent = q.text(2); row.order = q.number(3);
        row.title = q.text(4); row.url = q.text(5); row.username = q.text(6); row.deleted = deleted;
        rows.push_back(std::move(row));
    }
    return rows;
}

std::vector<Entry> SqlVault::site(std::string_view origin) const {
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
        Statement current(db_, R"sql(INSERT INTO items(id,revision,bookmarks,kind,parent,position,deleted,title,url,username,origin)
            VALUES(?,?,?,?,?,?,?,?,?,?,?) ON CONFLICT(id) DO UPDATE SET revision=excluded.revision,origin=excluded.origin,
            parent=excluded.parent,position=excluded.position,deleted=excluded.deleted,title=excluded.title,
            url=excluded.url,username=excluded.username)sql");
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
        execute(db_, "COMMIT");
    } catch (...) {
        sqlite3_exec(db_, "ROLLBACK", nullptr, nullptr, nullptr);
        throw;
    }
}
}
