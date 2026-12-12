#pragma once
// 本地 SQLCipher 与远端对象后端共用的事务、分页和快照边界，接口与平台界面无关。
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <tuple>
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
// 仅表示密钥未通过文件页或认证标签校验，调用方可尝试另一种凭据解释。
struct KeyRejected : Fault { using Fault::Fault; };
// 条件请求已经发送但尚未找到提交回执。保留操作身份供会话重连后只读核对。
struct UnconfirmedCommit : Fault {
    std::string operation;
    int64_t base;
    UnconfirmedCommit(std::string id, int64_t generation)
        : Fault("保存结果待确认，请连接后核对。"), operation(std::move(id)), base(generation) {}
};
std::string base64(const Bytes& value);
Bytes decode64(std::string_view value);
Bytes sha256(const Bytes& data);
// 远端格式 v3 固定使用 PBKDF2-HMAC-SHA256、600000 次迭代和每库随机的 32 字节盐。
Bytes remotePasswordKey(std::string_view password, const Bytes& salt);
Bytes encryptAuthenticated(const Bytes& key, Bytes clear, std::string_view context);
Bytes decryptAuthenticated(const Bytes& key, Bytes sealed, std::string_view context);

// 各宿主按自身 URL 解析器核对 HTTPS 来源，查询和实际填充均须核验。
std::string credentialOrigin(std::string_view url);
struct Entry {
    std::string id, kind, title, parent, url, username, notes, password;
    int64_t order{};
    bool deleted{};
    // 编辑表单沿用打开时看到的修订，其他会话已更新时提示用户重新核对。
    std::string revision{};
    // 详情与 AI 整理需要完整网址和原文依据。分页摘要只填充首个网址。
    std::vector<std::string> urls{};
    Json analysis{};
    bool editable() const { return kind == "bookmark" || kind == "folder" || kind == "login"; }
};

// 游标为上一页末条的 (排序值, UUID)，两者共同决定稳定顺序。
struct PageAfter { int64_t order{INT64_MIN}; std::string id; };
class RevisionStore {
public:
    virtual ~RevisionStore() = default;
    virtual const std::string& identity() const = 0;
    virtual const std::string& name() const = 0;
    virtual Bytes recoveryKey() const = 0;
    // 补存恢复密钥须针对当前会话重新验证主密码，不改变磁盘或远端对象。
    virtual void verifyMasterPassword(std::string_view password) const = 0;
    virtual int64_t generation() const = 0;
    virtual int64_t maxOrder(bool bookmarks) const = 0;
    virtual Json current(bool bookmarks) const = 0;
    virtual Json revision(bool bookmarks, std::string_view id) const = 0;
    virtual std::vector<Entry> summaries(bool bookmarks, bool deleted) const = 0;
    virtual std::vector<Entry> site(std::string_view origin) const = 0;
    virtual std::vector<Entry> directory(std::string_view parent, const PageAfter& after, size_t limit) const = 0;
    virtual std::vector<Entry> folders() const = 0;
    // 块不可变，返回仅在当前存储有效的引用。遍历历史时明确标出当前版本和所属视图。
    virtual std::string putChunk(const std::string& digest,const Bytes& data) = 0;
    virtual Bytes getChunk(const std::string& digest,const std::string& ref) const = 0;
    using Visit = std::function<void(bool bookmarks,bool current,const Json& revision)>;
    virtual void visitHistory(const Visit& visit) const = 0;
    virtual void commit(bool bookmarks, int64_t generation, std::span<const Json> revisions) = 0;
    virtual bool confirmed(const UnconfirmedCommit&) const { return false; }
};

}
