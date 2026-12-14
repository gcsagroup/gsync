#pragma once
// 托盘由主线程独立计时。即使窗口隐藏，服务仍可监听，任务栏和窗口图标始终保持静态。
#include "service.hpp"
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
        connect(&timer_, &QTimer::timeout, this, [this] {
            // 往返复用同一组图标，约两秒一个周期，不在定时回调中解析 SVG。
            const int peak = int(frames_.size()) - 1;
            phase_ = (phase_ + 1) % (2 * peak);
            setIcon(frames_.at(phase_ <= peak ? phase_ : 2 * peak - phase_));
        });
        refresh();
    }

  private:
    void refresh() {
        // 添加目录或校验失败也会发出 changed，不能重置正在播放的动画。
        if (state_ == service_.statusIcon())
            return;
        state_ = service_.statusIcon();
        still_ = service_.trayIcon();
        window_.setIcon(still_);
        QGuiApplication::setWindowIcon(still_);
        setToolTip(QGuiApplication::applicationName() + QStringLiteral(" · ") + service_.statusText());
        updateMotion();
    }

    void updateMotion() {
        timer_.stop();
        setIcon(still_);
        if (!available_ || !service_.running() || service_.stopping())
            return;
#if QT_VERSION >= QT_VERSION_CHECK(6, 12, 0)
        if (QGuiApplication::styleHints()->accessibility()->motionPreference() == Qt::MotionPreference::ReducedMotion)
            return;
#endif
        if (frames_.isEmpty()) {
            frames_.append(still_);
            for (qreal glow : {0.07, 0.25, 0.5, 0.75, 0.93, 1.0})
                frames_.append(service_.trayIcon(glow));
        }
        phase_ = 0;
        timer_.start(175);
    }

    DavService &service_;
    QWindow &window_;
    const bool available_;
    QUrl state_;
    QIcon still_;
    QList<QIcon> frames_;
    int phase_{};
    QTimer timer_;
};
