#pragma once
// WebDAV 设置仅在进程内持有密码；目录列表使用现有带并发检查的配置文件。
#include <QObject>
#include <QVariantList>
#include <QUrl>
#include "server.hpp"
#include <QIcon>

class DavService final : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool running READ running NOTIFY changed)
    Q_PROPERTY(bool stopping READ stopping NOTIFY changed)
    Q_PROPERTY(QUrl statusIcon READ statusIcon NOTIFY changed)
    Q_PROPERTY(QString statusText READ statusText NOTIFY changed)
    Q_PROPERTY(QString error READ error NOTIFY changed)
    Q_PROPERTY(QString root READ root CONSTANT)
    Q_PROPERTY(QVariantList routes READ routes NOTIFY changed)
  public:
    explicit DavService(pb::Path profile);
    ~DavService();
    bool running() const { return bool(server_); }
    bool stopping() const { return stopping_; }
    // 服务窗口、系统托盘及任务栏以同一监听状态决定图标，停止请求完成前单独显示。
    QUrl statusIcon() const;
    // 系统图标在 Gsync 标志右下角叠加同一状态标记，小图层直接按目标尺寸绘制。
    QIcon trayIcon() const;
    QString statusText() const;
    QString error() const { return error_; }
    QString root() const { return QString::fromStdWString((profile_ / L"WebDAV").wstring()); }
    // 停止时返回各目录相对地址，成功监听后才公布完整地址。
    QVariantList routes() const;
    Q_INVOKABLE QStringList addresses(bool https);
    Q_INVOKABLE void start(bool https, const QString &host, int port, const QString &folder, const QString &user,
                           const QString &password);
    // 先让 HTTP.sys 停止接受请求，再由完成通知释放实例。
    Q_INVOKABLE void stop();
    // 在线更新目录映射和持久化配置，失败时保留前一组可访问地址。
    Q_INVOKABLE bool directory(const QString &name, bool add);
  Q_SIGNALS:
    void changed();

  private:
    pb::Path profile_;
    pb::davhost::DirectoryList folders_;
    std::wstring prefix_;
    std::unique_ptr<pb::davhost::Server> server_;
    QString error_;
    bool stopping_{}, configReady_{};
};
