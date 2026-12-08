#pragma once
// Windows 保险库接口；解密后的状态由库实例持有，界面与同步线程通过成员函数访问。
#include <filesystem>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>
#include "json.hpp"

namespace pb {
using Json = nlohmann::json;
using Bytes = std::vector<unsigned char>;
using Path = std::filesystem::path;

struct Fault : std::runtime_error { using std::runtime_error::runtime_error; };
// 条件请求已经发送但尚未找到提交回执。保留操作身份供会话重连后只读核对。
struct UnconfirmedCommit : Fault {
    std::string operation;
    int64_t base;
    UnconfirmedCommit(std::string id, int64_t generation)
        : Fault("保存结果待确认，请连接后核对。"), operation(std::move(id)), base(generation) {}
};
constexpr size_t maxObject = 128 * 1024 * 1024;
std::wstring wide(std::string_view value);
std::string utf8(std::wstring_view value);
std::string base64(const Bytes& value);
Bytes decode64(std::string_view value);
Bytes readFile(const Path& path);
// 在目标目录生成临时文件、刷盘后原子替换。调用方负责选定可信的应用目录。
void writeAtomic(const Path& file, const Bytes& data);
bool objectName(std::string_view value);
Bytes sha256(const Bytes& data);
// 远端格式 v2 固定使用 PBKDF2-HMAC-SHA256、600000 次迭代和每库随机的 32 字节盐。
Bytes remotePasswordKey(std::string_view password, const Bytes& salt);
Bytes encryptAuthenticated(const Bytes& key, Bytes clear, std::string_view context);
Bytes decryptAuthenticated(const Bytes& key, Bytes sealed, std::string_view context);

class Storage {
public:
    virtual ~Storage() = default;
    virtual Bytes read(std::string_view name) = 0;
    virtual std::set<std::string> list() = 0;
    virtual bool create(std::string_view name, const Bytes& data) = 0;
};

std::shared_ptr<Storage> webdav(std::wstring_view address, std::wstring_view user, std::wstring_view password);

struct BookmarkURL { std::string title, url; };

struct Entry {
    std::string id, kind, title, parent, url, username, notes, password;
    int64_t order{};
    bool deleted{};
    // 编辑表单沿用打开时看到的修订，其他会话已更新时提示用户重新核对。
    std::string revision{};
    bool editable() const { return kind == "bookmark" || kind == "folder" || kind == "login"; }
};

struct SyncResult { size_t downloaded{}, uploaded{}; };

// 两个业务视图共享一个存储会话。提交时核对读快照版本以保护目录移动、级联删除等跨条目约束。
class RevisionStore {
public:
    virtual ~RevisionStore() = default;
    virtual const std::string& identity() const = 0;
    virtual const std::string& name() const = 0;
    virtual Bytes recoveryKey() const = 0;
    virtual int64_t generation() const = 0;
    virtual int64_t maxOrder(bool bookmarks) const = 0;
    virtual Json current(bool bookmarks) const = 0;
    virtual Json revision(bool bookmarks, std::string_view id) const = 0;
    virtual std::vector<Entry> summaries(bool bookmarks, bool deleted) const = 0;
    virtual std::vector<Entry> site(std::string_view origin) const = 0;
    virtual void commit(bool bookmarks, int64_t generation, std::span<const Json> revisions) = 0;
    virtual bool confirmed(const UnconfirmedCommit&) const { return false; }
};

class Vault {
public:
    // 保险库会话中的一个业务视图。设备身份与浏览器授权由应用配置目录持有。
    static std::shared_ptr<Vault> view(std::shared_ptr<RevisionStore> store, const Path& profile, bool bookmarks);
    // 在新库发布前生成跨平台固定的系统收藏目录。
    static Json initialBookmarks(const std::string& identity);
    static std::shared_ptr<Vault> open(const Path& file, std::string_view secret, bool recovery, bool bookmarks);
    static std::shared_ptr<Vault> openWithDeviceKey(const Path& file, const Bytes& key, bool bookmarks);
    static std::shared_ptr<Vault> restore(const Path& file, const Bytes& backup, std::string_view secret, bool recovery, bool bookmarks);
    static std::shared_ptr<Vault> connect(const Path& file, Storage& storage, std::string_view secret, bool bookmarks);
    ~Vault();
    Vault(const Vault&) = delete;
    Vault& operator=(const Vault&) = delete;

    std::string name() const;
    std::vector<Entry> entries(bool trash = false) const;
    // 仅返回该 HTTPS 来源的账号摘要。取用密码时仍须重新核对单条的当前网址。
    std::vector<Entry> site(std::string_view origin) const;
    std::vector<BookmarkURL> bookmarkURLs() const;
    Entry detail(std::string_view id) const;
    std::string save(const Entry& draft);
    bool confirmed(const UnconfirmedCommit& pending) const;
    void remove(std::string_view id);
    void recover(std::string_view id);
    void move(std::string_view id, int offset);
    // 网络收发不占用本机状态锁。下载按落盘时的最新修订合并，允许同步期间继续编辑。
    SyncResult sync(Storage& storage);
    // 即使后续上传失败，调用方也能获知本轮已持久化的下载和已经确认的上传数。
    void sync(Storage& storage, SyncResult& committed);
    Bytes deviceUnlockKey() const;
    // 空通道保留旧版扩展的密钥；新浏览器分别派生授权凭据，只能在已解锁收藏夹上调用。
    Bytes browserPairingKey(bool authorize, std::string_view channel = {}) const;
    Json browserSnapshot() const;
    // 基线表示浏览器上次看见的字段；只合并本端修改，避免旧父目录覆盖另一端的移动。
    std::pair<Json, bool> browserApply(const Json& updates, const Json& removed, const Json& baselines = Json::object());

private:
    Vault(std::shared_ptr<RevisionStore> store, const Path& profile, bool bookmarks);
    // 快照只用于需要树结构的批量操作，编辑单条时按身份读取目标和祖先。
    Json snapshot() const;
    void commitChanges(Json next, size_t original, int64_t generation);
    Vault(Path file, const Bytes& data, bool local, std::string_view secret, bool recovery, bool bookmarks,
          const Bytes* localKey = nullptr);
    void persist(Json next);
    std::string append(Json& target, const Json& item, const Json* parent, bool deleted);
    Json state(const Bytes& data) const;
    Json operation(const Bytes& data, std::string_view name, bool bookmarks) const;
    void exchange(Storage& storage, bool upload, SyncResult& committed);
    void writable() const;

    Path file_, profile_;
    std::shared_ptr<RevisionStore> store_;
    // 同一实例的状态和文件摘要一起提交；不同进程仍由 persist 中的文件锁和摘要检查协调。
    mutable std::mutex stateMutex_;
    Json header_, state_;
    std::string context_, device_;
    Bytes key_;
    std::optional<Bytes> localDigest_;
};
}
