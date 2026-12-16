#pragma once
// 新版 .gsync 本地存储。一个连接承载两个视图，历史版本和当前索引随同一事务提交。
#include "vault_store.hpp"
#include <span>

struct sqlite3;
namespace pb {
class SqlVault final : public RevisionStore {
public:
    // 用户可选择的本地库和备份统一使用 .gsync，大小写不影响识别。
    static bool hasFileSuffix(const Path& file);
    // SQLCipher 文件头的公开随机盐只用于定位本机授权，不能替代开库时的密钥和格式校验。
    static Bytes readFileSalt(const Path& file);
    // 已打开的库须使用建立连接时的盐，不能从可能已被替换的路径重新推断。
    const Bytes& fileSalt() const { return salt_; }
    // 仅在新路径发布已完整初始化的保险库。打开已有文件时先验证密钥、应用标识和格式版本。
    static std::shared_ptr<SqlVault> create(const Path& file, std::string_view password);
    // 用户解锁接受主密码或恢复密钥；后台复验仍使用指定凭据类型。
    static std::shared_ptr<SqlVault> unlock(const Path& file, std::string_view credential);
    static std::shared_ptr<SqlVault> open(const Path& file, std::string_view password, bool recovery = false);
    ~SqlVault();
    SqlVault(const SqlVault&) = delete;
    SqlVault& operator=(const SqlVault&) = delete;
    const std::string& identity() const override { return identity_; }
    const std::string& name() const override { return name_; }
    // 补存时按本文件原盐重新派生并比对。密钥副本只用于创建提示、用户复验后的补存或设备解锁。
    void verifyMasterPassword(std::string_view password) const override;
    Bytes recoveryKey() const override { return key_; }
    int64_t generation() const override;
    int64_t maxOrder(bool bookmarks) const override;
    // 全量书签交换需要枚举当前版本；普通列表只查询索引列，不展开密码、历史或附件。
    Json current(bool bookmarks) const override;
    std::vector<Entry> summaries(bool bookmarks, bool deleted) const override;
    std::vector<Entry> site(std::string_view origin) const override;
    std::vector<Entry> directory(std::string_view parent, const PageAfter& after, size_t limit) const override;
    std::vector<Entry> folders() const override;
    std::string putChunk(const std::string& digest,const Bytes& data) override;
    Bytes getChunk(const std::string& digest,const std::string& ref) const override;
    void visitHistory(const Visit& visit) const override;
    // 双向同步仅比较当前指针。只对发生分歧的条目读取历史，不在网络请求期间持有数据库读锁。
    using Heads = std::map<std::string, std::pair<bool, std::string>>;
    Heads syncHeads() const;
    std::vector<Json> itemHistory(const std::string& item) const;
    // 远端可能包含并发分支；补齐历史与切换当前指针必须同一事务完成，本地有新编辑时整批重算。
    void importRevisions(int64_t expected, const std::vector<Json>& missing, const Heads& winners);
    // 同一快照中的历史、获胜指针和附件写入新的加密库，核验后才发布到用户指定的备份路径。
    static void backup(const RevisionStore& source,const Path& file,std::string_view password,bool replace);
    Json revision(bool bookmarks, std::string_view item) const override;
    // 每个新版本携带它所替代的父版本。过期写入回滚整批，避免覆盖另一进程刚保存的条目。
    void commit(bool bookmarks, int64_t generation, std::span<const Json> revisions) override;
private:
    // 备份的私有暂存文件也需要完整创建和回读，内部路径由本实现生成。
    static std::shared_ptr<SqlVault> createFile(const Path& file, std::string_view password);
    static std::shared_ptr<SqlVault> openFile(const Path& file, std::string_view password, bool recovery);
    SqlVault() = default;
    void connect(const Path& file, const Bytes& key, const Bytes& salt, bool create);
    sqlite3* db_{};
    Path file_;
    Bytes key_, salt_;
    std::string identity_, name_;
    // 恢复访问者只在本线程的一致读快照中按摘要读取不可变块。
    mutable std::recursive_mutex mutex_;
};
}
