#pragma once
// Windows 客户端的业务视图、配对和文件操作，共享存储接口由统一保险库模块提供。
#include "vault_store.hpp"
namespace pb {
constexpr size_t maxObject = 128 * 1024 * 1024;
std::wstring wide(std::string_view value);
std::string utf8(std::wstring_view value);
Bytes readFile(const Path& path);
// 在目标目录生成临时文件、刷盘后原子替换。调用方负责选定可信的应用目录。
void writeAtomic(const Path& file, const Bytes& data);
bool objectName(std::string_view value);
class Storage {
public:
    virtual ~Storage() = default;
    virtual Bytes read(std::string_view name) = 0;
    virtual std::set<std::string> list() = 0;
    virtual bool create(std::string_view name, const Bytes& data) = 0;
};

std::shared_ptr<Storage> webdav(std::wstring_view address, std::wstring_view user, std::wstring_view password);
// 只读探测。首页准备新建时还须验证目录没有其他资源，认证失败或不兼容的目录不能当作空库。
bool inspectWebDAV(std::wstring_view address, std::wstring_view user, std::wstring_view password,bool requireEmpty);

struct BookmarkURL {
    std::string title, url;
    std::string itemID{};
};
struct AIChange {
    std::string id, revision;
    Json analysis;
    std::string folderID{}, folderRevision{}, newFolder{};
    bool move{};
};
struct AISettings {
    std::string endpoint, model, key;
    std::string provider = "openai";
};

struct SyncResult { size_t downloaded{}, uploaded{}; };

class Vault {
public:
    // 保险库会话中的一个业务视图。设备身份与浏览器授权由应用配置目录持有。
    static std::shared_ptr<Vault> view(std::shared_ptr<RevisionStore> store, const Path& profile, bool bookmarks);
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
    std::vector<Entry> directory(std::string_view parent, const PageAfter& after, size_t limit) const;
    std::vector<Entry> folders() const;
    // 网页工具的选择列表和分析使用同一份快照，包含每项的全部网址和修订。
    std::vector<BookmarkURL> bookmarkURLs(std::vector<Entry>* entries = nullptr) const;
    Entry detail(std::string_view id) const;
    std::string save(const Entry& draft);
    void applyAI(std::vector<AIChange>& changes);
    AISettings loadAISettings(std::string provider = {}) const;
    void saveAISettings(const AISettings& value) const;
    // 附件替换保留旧修订，复用未改变的块。只有清单或本地事务提交后才返回成功。
    Json attachments(std::string_view item) const;
    void attach(std::string_view item,std::string_view attachment,std::string name,const Bytes& data);
    Bytes attachment(std::string_view item,std::string_view attachment) const;
    std::shared_ptr<RevisionStore> storage() const { return store_; }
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
    Bytes localPurposeKey(std::string_view label) const;
    Path aiSettingsFile() const;
    Json aiProfiles() const;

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
