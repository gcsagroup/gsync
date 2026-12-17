#pragma once
// 仅保存成功监听过的服务配置，不含保险库密钥。明文对象限于读写和启动过程，不交给 QML。
#include "vault.hpp"
#include <QString>
#include <optional>

struct ServiceProfile {
    QString directory, host, user, password;
    int port{};
    bool https{};
    ~ServiceProfile();
};

// 配置放在当前用户应用目录内，独立于对外发布的数据目录和客户端的 WebDAV 授权。
class ServiceProfiles {
  public:
    explicit ServiceProfiles(const pb::Path &profile);
    // 省略路径时只取上次成功的服务。指定路径时找不到绝不借用其他目录的凭据。
    std::optional<ServiceProfile> find(const QString &directory = {}) const;
    // 新配置与最近一次选择原子提交。已有配置损坏时拒绝用不完整的内容覆盖。
    void save(const ServiceProfile &settings) const;

  private:
    pb::Path file_;
};
