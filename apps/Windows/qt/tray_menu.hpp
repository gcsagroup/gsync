#pragma once
// 两个 Windows 入口共用托盘菜单。Qt 负责鼠标、键盘、辅助功能与屏幕边界，业务状态由各自窗口提供。
#include <QMenu>
#include <functional>

class QSystemTrayIcon;

class TrayMenu : public QMenu {
  public:
    // 托盘与主窗由入口持有，均须比菜单活得更久。左键和打开命令调用同一个恢复入口。
    TrayMenu(const QString &title, QSystemTrayIcon &tray, const std::function<void()> &activate);

  protected:
    // 使用系统 Fluent / MDL2 字形，菜单图标独立于服务托盘的动画帧。
    enum class Glyph : char16_t {
        Open = 0xE8A7, Lock = 0xE72E, Settings = 0xE713, Start = 0xE768, Stop = 0xE71A,
        Copy = 0xE8C8, Folder = 0xE8B7, Exit = 0xE7E8
    };
    enum class Tone { Neutral, Active, Pending };

    // 返回的操作归菜单所有，调用方可在状态变化时调整可见性和可用性。
    QAction *command(const QString &text, Glyph glyph, std::function<void()> invoke);
    void setStatus(const QString &text, Tone tone);
    void paintEvent(QPaintEvent *event) override;

  private:
    QAction *header_;
    QString status_;
    Tone tone_ = Tone::Neutral;
    QIcon brand_;
    QFont symbols_;
};
