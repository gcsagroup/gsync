#pragma once
// WebDAV 密码只在本次会话内使用。数据目录、连接清单和监听服务由这里统一管理。
#include <QObject>
#include <QVariantList>
#include <QUrl>
#include <optional>
#include "server.hpp"
#include <QIcon>

class DavService final : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool running READ running NOTIFY changed)
    Q_PROPERTY(bool stopping READ stopping NOTIFY changed)
    Q_PROPERTY(int rotationDuration READ rotationDuration CONSTANT)
    Q_PROPERTY(QString statusText READ statusText NOTIFY changed)
    Q_PROPERTY(QString error READ error NOTIFY changed)
    Q_PROPERTY(QString root READ root NOTIFY rootChanged)
    Q_PROPERTY(bool directoriesReady READ directoriesReady NOTIFY changed)
    Q_PROPERTY(QVariantList routes READ routes NOTIFY changed)
  public:
    explicit DavService(pb::Path root = pb::davhost::defaultDataDirectory());
    ~DavService();
    bool running() const { return bool(server_); }
    bool stopping() const { return stopping_; }
    // 窗口与托盘共用顺时针走完一圈的毫秒数。
    static constexpr int rotationDuration() { return 1440; }
    // 托盘和任务栏图标区分停止中与已停止，窗口内的提示由 QML 根据相同状态绘制。
    QUrl statusIcon() const;
    // 窗口与任务栏沿用应用图标原始尺寸和留白，不叠加动画。
    QIcon windowIcon() const;
    // 托盘专用满幅图标。运行时可传入一圈的进度 [0, 1)，省略时只显示静态状态。
    QIcon trayIcon(std::optional<qreal> progress = std::nullopt) const;
    QString statusText() const;
    QString error() const { return error_; }
    // 选择位置只读清单，不创建目录。运行期间禁止将地址绑定到另一个位置。
    QString root() const { return QString::fromStdWString(root_.native()); }
    bool directoriesReady() const { return configReady_; }
    Q_INVOKABLE void selectRoot(const QString &folder);
    // 停止时返回各目录相对地址，成功监听后才公布完整地址。
    QVariantList routes() const;
    Q_INVOKABLE QStringList addresses(bool https);
    // 使用当前清单所在的根目录启动，避免界面路径与实际发布的位置不一致。
    Q_INVOKABLE void start(bool https, const QString &host, int port, const QString &user, const QString &password);
    // 先让 HTTP.sys 停止接受请求，再由完成通知释放实例。
    Q_INVOKABLE void stop();
    // 在线更新目录映射和持久化配置，失败时保留前一组可访问地址。
    Q_INVOKABLE bool directory(const QString &name, bool add);
  Q_SIGNALS:
    void changed();
    void rootChanged();

  private:
    void reloadDirectories();
    pb::Path root_;
    pb::davhost::DirectoryList folders_;
    std::wstring prefix_;
    std::unique_ptr<pb::davhost::Server> server_;
    QString error_;
    bool stopping_{}, configReady_{};
};
