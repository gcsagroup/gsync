#pragma once
// Windows 登录和关闭偏好仅作用于当前用户。客户端和同步服务分开登记，不依赖保险库或数据目录。
#include <QObject>

class Startup final : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool enabled READ enabled NOTIFY changed)
    Q_PROPERTY(bool hidden READ hidden CONSTANT)
    Q_PROPERTY(bool closeToTray READ closeToTray NOTIFY closeToTrayChanged)
  public:
    enum class Program { Client, Server };
    // 仅同步服务在登录启动且有托盘时隐藏首帧。客户端始终显示主窗口。
    Startup(Program program, bool hidden, QObject *parent = nullptr);
    static bool requested(int argc, char **argv);
    bool hidden() const { return hidden_; }
    bool enabled() const;
    // 写入后按实际登记结果刷新开关，错误由当前窗口提示。
    Q_INVOKABLE void setEnabled(bool enable);
    // 客户端关闭偏好独立于开机启动，默认退出。服务端沿用原有的固定托盘行为。
    bool closeToTray() const;
    Q_INVOKABLE void setCloseToTray(bool enable);

  Q_SIGNALS:
    void changed();
    void closeToTrayChanged();
    void failed(const QString &title, const QString &reason);

  private:
    const wchar_t *name_;
    const bool hidden_;
    const QString command_;
};
