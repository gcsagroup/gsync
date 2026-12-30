#pragma once
// Windows 客户端的业务视图、配对和文件操作，共享存储接口由统一保险库模块提供。
#include "vault_store.hpp"
namespace pb {
// 桌面客户端与浏览器宿主共享同一份用户配置。只使用 Gsync 自己的凭据和设备身份，不读取旧产品配置。
inline Path clientProfile(const wchar_t* localAppData) {
    if (!localAppData || !*localAppData) throw Fault("无法定位本机应用数据目录。");
    return Path(localAppData) / L"Gsync";
}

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
// 只读探测。认证失败或含其他资源的目录不能当作空库。本地同步可提前排除身份不符的清单。
bool inspectWebDAV(std::wstring_view address, std::wstring_view user, std::wstring_view password, bool requireEmpty,
                   std::string_view expectedIdentity = {});

struct BookmarkURL {
    std::string title, url;
    std::string itemID{};
};
// 摘要和移动在同一库事务中校验条目修订，目标为已有目录时也校验其原始修订。
struct AIChange {
    std::string id, revision;
    Json analysis;
    std::string folderID{}, folderRevision{}, newFolder{};
    bool move{};
};
// 模型密钥属于当前服务配置；只在解锁会话中解密和使用。
struct AISettings {
    std::string endpoint, model, key;
    std::string provider = "openai";
};

// 只能复用网址列表完全一致、且逐项原文依据仍完整的成功结果。
bool reusableBookmarkAnalysis(const Entry& entry);

// 源文件只在提交时读取。空身份表示新增，已有身份配空路径表示解除引用。
struct AttachmentChange { std::string id; Path source; };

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
    // 指定 entries 时从同一快照取得身份、网址、修订与阅读结果，不带备注、密码或附件。
    std::vector<BookmarkURL> bookmarkURLs(std::vector<Entry>* entries = nullptr) const;
    // 需要附件时从同一条修订提取身份与名称，显示列表无需读取正文或再次查询远端。
    struct AttachmentInfo { std::string id, name; };
    Entry detail(std::string_view id, std::vector<AttachmentInfo>* files = nullptr) const;
    // 字段与暂存附件共同生成一条修订，保存失败不会发布部分草稿。
    std::string save(const Entry& draft, std::span<const AttachmentChange> files = {});
    // 仅按预览时的修订批量提交，过期条目或目标目录会使整批失败。
    void applyAI(std::vector<AIChange>& changes);
    // 跨篇结论只在本机加密缓存。按本次有序来源和分析内容的指纹查询，未命中或损坏返回空值。
    Json loadAIDigest(const Bytes& fingerprint) const;
    // 仅在摘要事务成功后调用。缓存写入失败不影响保险库中已保存的结果。
    bool saveAIDigest(const Bytes& fingerprint, const Json& digest) const;
    // 模型凭据仅在本机持久化，由当前库的派生秘密和 Windows DPAPI 共同保护。
    AISettings loadAISettings(std::string provider = {}) const;
    void saveAISettings(const AISettings& value) const;
    // 附件替换保留旧修订，复用未改变的块。只有清单或本地事务提交后才返回成功。
    Json attachments(std::string_view item) const;
    void attach(std::string_view item,std::string_view attachment,std::string name,const Bytes& data);
    // 详情页直接操作附件时核对看到的条目版本，同时保留历史修订引用的内容块。
    void changeAttachments(std::string_view item, std::string_view revision, std::span<const AttachmentChange> files);
    // 预览与下载绑定详情页版本，回收站只允许读取明确选中的版本。省略版本仅供读取活动条目的最新内容。
    Bytes attachment(std::string_view item,std::string_view attachment,std::string_view expected = {}) const;
    std::shared_ptr<RevisionStore> storage() const { return store_; }
    // 仅给 Windows 本机同步配置提供独立的 DPAPI 熵，不暴露主密码，也不复用浏览器配对材料。
    Bytes syncBindingKey(std::string_view path) const { return localPurposeKey("webdav-sync-v1|" + std::string(path)); }
    bool confirmed(const UnconfirmedCommit& pending) const;
    void remove(std::string_view id);
    void recover(std::string_view id);
    void move(std::string_view id, int offset);
    // 拖动仅修改父目录和排序。锚点为空时追加，过期的位置和循环目录在提交前拒绝。
    void placeBookmark(std::string_view item, std::string_view oldParent, std::string_view folder,
                       std::string_view anchor, bool after);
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
    Json aiDigests() const;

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
