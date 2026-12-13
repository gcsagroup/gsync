#pragma once
// 配置独立的 Qt 模态窗口。业务窗口继续拥有独立句柄，恢复密钥的捕获保护仅施加于该句柄。
#include <QWindow>
#include <windows.h>
#include <dwmapi.h>

inline void configureDialogWindow(QWindow &window, QWindow *owner, const QString &title) {
    window.setFlags(Qt::Dialog | Qt::FramelessWindowHint | Qt::WindowCloseButtonHint);
    window.setModality(Qt::ApplicationModal);
    window.setTransientParent(owner);
    window.setTitle(title);
    // 系统合成器绘制独立窗口的外角；不支持圆角的 Windows 版本沿用矩形边框。
    const DWM_WINDOW_CORNER_PREFERENCE corners = DWMWCP_ROUND;
    DwmSetWindowAttribute(reinterpret_cast<HWND>(window.winId()), DWMWA_WINDOW_CORNER_PREFERENCE,
                          &corners, sizeof(corners));
}
