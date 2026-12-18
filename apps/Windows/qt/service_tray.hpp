#pragma once
// 托盘由主线程独立计时。即使窗口隐藏，服务仍可监听，任务栏和窗口图标始终保持静态。
#include "service.hpp"
#include "tray_menu.hpp"
#include <QApplication>
#include <QClipboard>
#include <QDesktopServices>
#include <QFileInfo>
#include <QGuiApplication>
#include <QSystemTrayIcon>
#include <QTimer>
#include <QWindow>
#if QT_VERSION >= QT_VERSION_CHECK(6, 12, 0)
#include <QAccessibilityHints>
#include <QStyleHints>
#endif

class ServiceTray final : public QSystemTrayIcon {
  public:
    // 窗口和服务由入口持有，生命周期覆盖托盘。没有系统托盘时仅设置窗口状态图标。
    ServiceTray(DavService &service, QWindow &window, bool available)
        : service_(service), window_(window), available_(available) {
        connect(&service_, &DavService::changed, this, &ServiceTray::refresh);
#if QT_VERSION >= QT_VERSION_CHECK(6, 12, 0)
        connect(QGuiApplication::styleHints()->accessibility(), &QAccessibilityHints::motionPreferenceChanged,
                this, &ServiceTray::updateMotion);
#endif
        // Windows 粗粒度定时器会把 40 毫秒延长到约 47 毫秒，让托盘逐渐落后于窗口。
        timer_.setTimerType(Qt::PreciseTimer);
        connect(&timer_, &QTimer::timeout, this, [this] {
            // 只前进，不倒放。计时器内仅切换已缓存图标，不重新绘制光迹。
            phase_ = (phase_ + 1) % frames_.size();
            setIcon(frames_.at(phase_));
        });
        refresh();
    }

  private:
    void refresh() {
        // 添加目录或校验失败也会发出 changed，不能重置正在播放的动画。
        if (state_ == service_.statusIcon())
            return;
        state_ = service_.statusIcon();
        // 托盘去掉透明留白，窗口和任务栏不能沿用这份放大的图标。
        const auto windowIcon = service_.windowIcon();
        window_.setIcon(windowIcon);
        QGuiApplication::setWindowIcon(windowIcon);
        setToolTip(QGuiApplication::applicationName() + QStringLiteral(" · ") + service_.statusText());
        updateMotion();
    }

    bool shouldRotate() const {
        if (!available_ || !service_.running() || service_.stopping())
            return false;
#if QT_VERSION >= QT_VERSION_CHECK(6, 12, 0)
        if (QGuiApplication::styleHints()->accessibility()->motionPreference() == Qt::MotionPreference::ReducedMotion)
            return false;
#endif
        return true;
    }

    void updateMotion() {
        timer_.stop();
        if (!shouldRotate()) {
            setIcon(service_.trayIcon());
            return;
        }
        // 每 40 毫秒前进 10 度，首次运行时缓存一圈。
        constexpr int frameCount = 36;
        if (frames_.isEmpty()) {
            for (int frame = 0; frame < frameCount; ++frame)
                frames_.append(service_.trayIcon(qreal(frame) / frameCount));
        }
        phase_ = 0;
        setIcon(frames_.first());
        timer_.start(DavService::rotationDuration() / frameCount);
    }

    DavService &service_;
    QWindow &window_;
    const bool available_;
    QUrl state_;
    QList<QIcon> frames_;
    int phase_{};
    QTimer timer_;
};

// 服务动作使用主窗当前表单。用户手动启停即接管登录重试，避免稍后自动重新监听。
class ServiceTrayMenu final : public TrayMenu {
  public:
    // 运行中才允许复制完整地址，停止过程不接受新的启停命令。
    ServiceTrayMenu(ServiceTray &tray, DavService &service, QWindow &window, QTimer &retry,
                    const std::function<void()> &activate)
        : TrayMenu(tr("Gsync 同步服务"), tray, activate) {
        // 启动失败回到表单，避免在后台静默切换地址或账号。
        auto *start = command(tr("启动服务"), Glyph::Start, [&service, &window, &retry, activate] {
            retry.stop();
            if (service.running() || service.stopping()) return;
            QMetaObject::invokeMethod(&window, "startService");
            if (!service.running() || !service.error().isEmpty()) activate();
        });
        auto *stop = command(tr("停止服务"), Glyph::Stop, [&service, &retry] {
            retry.stop();
            service.stop();
        });
        auto *copy = command(tr("复制默认连接地址"), Glyph::Copy, [&service] {
            // 路由可能在菜单显示期间失效，复制前再次确认仍在监听。
            if (service.running() && !service.stopping())
                QApplication::clipboard()->setText(service.routes().first().toMap()["url"].toString());
        });
        auto *folder = command(tr("打开数据目录"), Glyph::Folder, [&service, activate] {
            if (!QFileInfo(service.root()).isDir() || !QDesktopServices::openUrl(QUrl::fromLocalFile(service.root())))
                activate();
        });
        addSeparator();
        command(tr("退出程序"), Glyph::Exit, &QApplication::quit);
        const auto refresh = [this, &service, start, stop, copy, folder] {
            setStatus(service.statusText(), service.stopping() ? Tone::Pending
                               : service.running() ? Tone::Active : Tone::Neutral);
            start->setVisible(!service.running());
            stop->setVisible(service.running());
            stop->setEnabled(!service.stopping());
            copy->setEnabled(service.running() && !service.stopping());
            folder->setEnabled(QFileInfo(service.root()).isDir());
        };
        connect(&service, &DavService::changed, this, refresh);
        connect(this, &QMenu::aboutToShow, this, refresh);
        refresh();
    }
};
