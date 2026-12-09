#pragma once
// Windows 保险库接口；解密后的状态由库实例持有，界面与同步线程通过成员函数访问。
#include <filesystem>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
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

struct Entry {
    std::string id, kind, title, parent, url, username, notes, password;
    int64_t order{};
    bool deleted{};
    std::string revision{};
    std::vector<std::string> urls{};
    Json analysis{};
    bool editable() const { return kind == "bookmark" || kind == "folder" || kind == "login"; }
};

struct SyncResult { size_t downloaded{}, uploaded{}; };

class Vault {
public:
    static std::shared_ptr<Vault> open(const Path& file, std::string_view secret, bool recovery, bool bookmarks);
    static std::shared_ptr<Vault> openWithDeviceKey(const Path& file, const Bytes& key, bool bookmarks);
    static std::shared_ptr<Vault> restore(const Path& file, const Bytes& backup, std::string_view secret, bool recovery, bool bookmarks);
    static std::shared_ptr<Vault> connect(const Path& file, Storage& storage, std::string_view secret, bool bookmarks);
    ~Vault();
    Vault(const Vault&) = delete;
    Vault& operator=(const Vault&) = delete;

    std::string name() const;
    std::vector<Entry> entries(bool trash = false) const;
    std::vector<BookmarkURL> bookmarkURLs() const;
    Entry detail(std::string_view id) const;
    std::string save(const Entry& draft);
    void applyAI(std::vector<AIChange>& changes);
    AISettings loadAISettings(std::string provider = {}) const;
    void saveAISettings(const AISettings& value) const;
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

    Path file_;
    // 同一实例的状态和文件摘要一起提交；不同进程仍由 persist 中的文件锁和摘要检查协调。
    mutable std::mutex stateMutex_;
    Json header_, state_;
    std::string context_, device_;
    Bytes key_;
    std::optional<Bytes> localDigest_;
};
}
