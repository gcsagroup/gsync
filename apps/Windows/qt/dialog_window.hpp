#pragma once
// 原生选择器和 Qt 独立弹窗共用首次定位。恢复密钥的捕获保护仅施加于其独立句柄。
#include <QWindow>
#include <windows.h>
#include <dwmapi.h>
#include <algorithm>

// 使用宿主屏幕的工作区和原生像素。选择器可能在首次显示过程中才给出最终尺寸，不能只取旧窗口矩形。
inline bool dialogOrigin(HWND owner, LONG width, LONG height, POINT &origin) {
    RECT parent{};
    MONITORINFO monitor{sizeof(monitor)};
    if (!owner || IsIconic(owner) || width <= 0 || height <= 0 || !GetWindowRect(owner, &parent) ||
        !GetMonitorInfoW(MonitorFromWindow(owner, MONITOR_DEFAULTTONEAREST), &monitor))
        return false;
    const auto &work = monitor.rcWork;
    const auto center = [](LONG start, LONG end, LONG size, LONG low, LONG high) {
        return std::clamp(start + (end - start - size) / 2, low, std::max(low, high - size));
    };
    origin.x = center(parent.left, parent.right, width, work.left, work.right);
    origin.y = center(parent.top, parent.bottom, height, work.top, work.bottom);
    return true;
}

// 已显示的窗口不能用第二次 SetWindowPos 拉回中心，否则会露出中间位置。
inline void centerBeforeShow(HWND dialog, HWND owner) {
    RECT bounds{};
    POINT origin{};
    if (!IsWindowVisible(dialog) && GetWindowRect(dialog, &bounds) &&
        dialogOrigin(owner, bounds.right - bounds.left, bounds.bottom - bounds.top, origin) &&
        (origin.x != bounds.left || origin.y != bounds.top))
        SetWindowPos(dialog, nullptr, origin.x, origin.y, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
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
