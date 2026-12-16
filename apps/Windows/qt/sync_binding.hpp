#pragma once
// 本机的双向同步授权。只在原 Windows 账号解锁同一个本地文件时使用，不进入保险库备份。
#include "dav_credentials.hpp"
#include <QString>

struct SyncAccess {
    QString address;
    pb::DavCredentials server;
    std::string remoteKey;
    ~SyncAccess() { SecureZeroMemory(remoteKey.data(), remoteKey.size()); }
};

class SyncBinding {
  public:
    // 复制文件与恢复备份均不会继承原文件的主动上传权限。
    SyncBinding(const pb::Path &profile, const pb::Vault &vault, const QString &file);
    ~SyncBinding();
    SyncBinding(const SyncBinding &) = delete;
    SyncBinding &operator=(const SyncBinding &) = delete;
    bool exists() const;
    // 认证后的配置中只有服务器账号和远端解锁材料，绝不保存用户输入的保险库主密码。
    void save(const SyncAccess &access) const;
    std::shared_ptr<SyncAccess> read() const;
    // 解除绑定只移除本机授权文件，不向服务器发出删除请求。
    void remove() const;
  private:
    pb::Path path_;
    pb::Bytes entropy_;
};
