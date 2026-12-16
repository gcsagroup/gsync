#pragma once
// 已打开的本地库专用同步控制器。与首页直连会话隔离，断网时本地读写仍可继续。
#include "sync_binding.hpp"
#include <QObject>
#include <QTimer>
#include <QThreadPool>

class WebDavSync final : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool linked READ linked NOTIFY changed)
    Q_PROPERTY(bool busy READ busy NOTIFY changed)
    Q_PROPERTY(QString address READ address NOTIFY changed)
    Q_PROPERTY(QString error READ error NOTIFY changed)
  public:
    WebDavSync();
    ~WebDavSync();
    // 每次解锁、切换文件或锁定都撤销上一代后台任务；直连 WebDAV 时没有本地同步目标。
    void attach(const pb::Path &profile, const std::shared_ptr<pb::Vault> &vault, const QString &file);
    void reset();
    bool linked() const { return linked_; }
    bool busy() const { return busy_; }
    QString address() const { return access_ ? access_->address : QString{}; }
    QString error() const { return error_; }
    // 首次探测严格只读，确认时再次检查目标状态，禁止以已有目录替换空目录。
    Q_INVOKABLE void inspect(const QString &address, const QString &user, const QString &password);
    Q_INVOKABLE void confirm(const QString &master);
    Q_INVOKABLE void cancel();
    // 手动同步与定时同步共用串行任务。短时间连续编辑只触发一次网络交换。
    Q_INVOKABLE void synchronize();
    void edited();
    Q_INVOKABLE void unlink();
  Q_SIGNALS:
    void changed();
    void inspected(bool existing);
    void established();
    void imported();
  private:
    struct Context;
    using Completion = std::function<void()>;
    void start(std::function<Completion()> work);
    QTimer timer_;
    QThreadPool pool_;
    std::shared_ptr<Context> context_;
    std::shared_ptr<SyncAccess> access_;
    std::shared_ptr<pb::RevisionStore> peer_;
    QString error_;
    bool linked_{}, busy_{}, existing_{}, again_{};
};
