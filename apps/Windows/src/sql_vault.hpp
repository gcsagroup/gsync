#pragma once
// 新版 .pbsync 本地存储。一个连接承载两个视图，历史版本和当前索引随同一事务提交。
#include "vault.hpp"
#include <span>

struct sqlite3;
namespace pb {
class SqlVault final : public RevisionStore {
public:
    // 仅在新路径发布已完整初始化的保险库。打开已有文件时先验证密钥、应用标识和格式版本。
    static std::shared_ptr<SqlVault> create(const Path& file, std::string_view password);
    static std::shared_ptr<SqlVault> open(const Path& file, std::string_view password, bool recovery = false);
    ~SqlVault();
    SqlVault(const SqlVault&) = delete;
    SqlVault& operator=(const SqlVault&) = delete;
    const std::string& identity() const override { return identity_; }
    const std::string& name() const override { return name_; }
    // 恢复密钥与本文件随机盐绑定；调用方只在用户明确要求恢复或启用设备解锁时取用。
    Bytes recoveryKey() const override { return key_; }
    int64_t generation() const override;
    int64_t maxOrder(bool bookmarks) const override;
    // 全量书签交换需要枚举当前版本；普通列表只查询索引列，不展开密码、历史或附件。
    Json current(bool bookmarks) const override;
    std::vector<Entry> summaries(bool bookmarks, bool deleted) const override;
    std::vector<Entry> site(std::string_view origin) const override;
    Json revision(bool bookmarks, std::string_view item) const override;
    // 每个新版本携带它所替代的父版本。过期写入回滚整批，避免覆盖另一进程刚保存的条目。
    void commit(bool bookmarks, int64_t generation, std::span<const Json> revisions) override;
private:
    SqlVault() = default;
    void connect(const Path& file, const Bytes& key, const Bytes& salt, bool create);
    sqlite3* db_{};
    Bytes key_;
    std::string identity_, name_;
    mutable std::mutex mutex_;
};
}
