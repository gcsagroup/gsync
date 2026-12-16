#pragma once
// 只在本机用户配置中记录按库隔离的 Hello 授权，不改库文件，也不随 WebDAV 或备份传递。
#include "sql_vault.hpp"
#include <QString>
#include <windows.h>
#include <atomic>

class HelloBinding {
  public:
    // 打开状态以连接中的原始盐为准，锁定时从所选文件头重新读取。调用者只传本地库。
    HelloBinding(const pb::Path &profile, const QString &file, const pb::Bytes &salt);
    // 仅检查配置目录，未启用过的路径无需在启动时访问原磁盘。
    static bool hasRecords(const pb::Path &profile, const QString &file);
    // 无授权或记录损坏时仍可用主密码打开并重新启用。
    bool registered() const;
    // 先核实文件对应的授权，再请 Windows 解封。只有当前任务仍有效才打开该文件。
    static std::shared_ptr<pb::SqlVault> unlock(const pb::Path &profile, const QString &file, HWND owner,
                                                const std::atomic_bool &cancelled);
    // 确认系统密钥已删除后才撤销本地记录。
    void remove() const;

    // 工作线程仅准备授权。只有仍在当前弹窗的请求可以提交，取消或写入失败须回收新建的私钥。
    class Enrollment {
      public:
        Enrollment(const pb::Path &profile, const QString &file, HWND owner, const pb::SqlVault &store);
        ~Enrollment();
        Enrollment(const Enrollment &) = delete;
        // 成功返回后授权才可跨进程使用。
        void commit();

      private:
        pb::Path path_;
        std::wstring id_;
        pb::Bytes sealed_;
    };

  private:
    pb::Bytes read() const;
    pb::Path path_;
    QByteArray scope_;
};
