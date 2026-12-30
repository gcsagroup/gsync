#pragma once
// 仅保存成功监听过的服务配置，不含保险库密钥。明文对象限于读写和启动过程，不交给 QML。
#include "vault.hpp"
#include <QString>
#include <optional>

// 单个监听目录的完整设置。仅比较同一次保存的实际字段，禁止向界面传递密码。
struct ServiceProfile {
    QString directory, host, user, password;
    int port{};
    bool https{};
    bool operator==(const ServiceProfile &) const = default;
    ~ServiceProfile();
};

// 配置放在当前用户应用目录内，独立于对外发布的数据目录和客户端的 WebDAV 授权。
class ServiceProfiles {
  public:
    explicit ServiceProfiles(const pb::Path &profile);
    // 省略路径时只取上次成功的服务。指定路径时找不到绝不借用其他目录的凭据。
    std::optional<ServiceProfile> find(const QString &directory = {}) const;
    // 新配置与最近一次选择原子提交。拒绝损坏的旧文件或无效的新设置，最近配置未变时不重写。
    void save(const ServiceProfile &settings) const;

  private:
    pb::Path file_;
};
