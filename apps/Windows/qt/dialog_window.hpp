#pragma once
// 原生选择器和 Qt 独立弹窗共用首次定位。恢复密钥的捕获保护仅施加于其独立句柄。
#include <QWindow>
#include <windows.h>
#include <dwmapi.h>
#include <algorithm>

// 等系统或 QML 确定最终尺寸后、窗口可见前定位。用同一显示器的物理像素计算，不能跨屏混用逻辑坐标。
inline void centerBeforeShow(HWND dialog, HWND owner) {
    RECT parent{}, bounds{};
    MONITORINFO monitor{sizeof(monitor)};
    if (!owner || IsIconic(owner) || IsWindowVisible(dialog) || !GetWindowRect(owner, &parent) ||
        !GetWindowRect(dialog, &bounds) || !GetMonitorInfoW(MonitorFromWindow(owner, MONITOR_DEFAULTTONEAREST), &monitor))
        return;
    const auto &work = monitor.rcWork;
    const auto center = [](LONG start, LONG end, LONG size, LONG low, LONG high) {
        return std::clamp(start + (end - start - size) / 2, low, std::max(low, high - size));
    };
    const auto x = center(parent.left, parent.right, bounds.right - bounds.left, work.left, work.right);
    const auto y = center(parent.top, parent.bottom, bounds.bottom - bounds.top, work.top, work.bottom);
    if (x != bounds.left || y != bounds.top)
        SetWindowPos(dialog, nullptr, x, y, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
}

// 创建句柄时先指定宿主；此时 Qt Quick 可能尚未加载内容，定位留到实际显示前。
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

// 独立业务窗口使用最终尺寸定位，不对已显示的窗口做二次移动。
inline void showDialogWindow(QWindow &window) {
    if (auto *owner = window.transientParent())
        centerBeforeShow(reinterpret_cast<HWND>(window.winId()), reinterpret_cast<HWND>(owner->winId()));
    window.show();
}
