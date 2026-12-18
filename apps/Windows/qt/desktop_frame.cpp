// 只接管 Qt 顶层主窗的非客户区。标题区使用 QML 逻辑尺寸，命中与工作区计算使用当前显示器的物理像素。
#include "ui_tools.hpp"
#include "window_frame.hpp"
#include <QGuiApplication>
#include <QIcon>
#include <QVariant>

namespace {
LRESULT frameHit(HWND hwnd, QWindow &window, LPARAM position) {
    if (window.visibility() == QWindow::FullScreen)
        return HTCLIENT;
    POINT point{GET_X_LPARAM(position), GET_Y_LPARAM(position)};
    ScreenToClient(hwnd, &point);
    RECT client{};
    GetClientRect(hwnd, &client);
    const int dpi = GetDpiForWindow(hwnd);
    const auto px = [dpi](int dip) { return MulDiv(dip, dpi, 96); };
    const int edgeX = client.right - point.x;
    const auto edge = pb::mainResizeBorder(hwnd, dpi);
    const bool left = point.x < edge.cx, right = edgeX <= edge.cx;
    if (point.y < edge.cy) return left ? HTTOPLEFT : right ? HTTOPRIGHT : HTTOP;
    if (point.y >= client.bottom - edge.cy) return left ? HTBOTTOMLEFT : right ? HTBOTTOMRIGHT : HTBOTTOM;
    if (left) return HTLEFT;
    if (right) return HTRIGHT;
    if (point.y >= px(window.property("captionHeight").toInt())) return HTCLIENT;
    const int button = window.property("captionButtonWidth").toInt();
    if (point.y < px(32) && edgeX > px(button) && edgeX <= px(2 * button)) return HTMAXBUTTON;
    if (edgeX <= px(3 * button + window.property("captionActionWidth").toInt())) return HTCLIENT;
    return HTCAPTION;
}

LRESULT CALLBACK desktopFrameProc(HWND hwnd, UINT message, WPARAM w, LPARAM l, UINT_PTR id, DWORD_PTR data) {
    auto &window = *reinterpret_cast<QWindow *>(data);
    switch (message) {
    case WM_NCCALCSIZE: return 0;
    case WM_NCHITTEST: return frameHit(hwnd, window, l);
    case WM_GETMINMAXINFO:
        if (window.visibility() != QWindow::FullScreen) {
            const int dpi = GetDpiForWindow(hwnd);
            pb::mainWindowLimits(hwnd, *reinterpret_cast<MINMAXINFO *>(l),
                MulDiv(window.minimumWidth(), dpi, 96), MulDiv(window.minimumHeight(), dpi, 96));
            return 0;
        }
        break;
    case WM_NCMOUSEMOVE: {
        const bool over = w == HTMAXBUTTON;
        if (over != window.property("snapHovered").toBool()) {
            window.setProperty("snapHovered", over);
            if (over) {
                TRACKMOUSEEVENT tracking{sizeof(tracking), TME_LEAVE | TME_NONCLIENT, hwnd, 0};
                TrackMouseEvent(&tracking);
            }
        }
        break;
    }
    case WM_NCMOUSELEAVE:
    case WM_CANCELMODE:
        window.setProperty("snapHovered", false);
        break;
    case WM_NCLBUTTONDOWN:
    case WM_NCLBUTTONUP:
        if (w == HTMAXBUTTON) {
            // 保留系统贴靠菜单的命中码；点击通过同一 Qt 按钮处理，拖出释放时会取消。
            POINT point{GET_X_LPARAM(l), GET_Y_LPARAM(l)};
            ScreenToClient(hwnd, &point);
            const bool press = message == WM_NCLBUTTONDOWN;
            return SendMessageW(hwnd, press ? WM_LBUTTONDOWN : WM_LBUTTONUP, press ? MK_LBUTTON : 0,
                                MAKELPARAM(point.x, point.y));
        }
        break;
    case WM_NCDESTROY:
        RemoveWindowSubclass(hwnd, desktopFrameProc, id);
        break;
    }
    return DefSubclassProc(hwnd, message, w, l);
}
} // namespace

void UiTools::prepareDesktopWindow(QWindow *window) {
    if (!window) return;
    // 无边框主窗首次显示前显式绑定原始图标，不能使用托盘的小尺寸动画帧。
    const auto icon = QGuiApplication::windowIcon();
    if (!icon.isNull()) window->setIcon(icon);
    const auto hwnd = reinterpret_cast<HWND>(window->winId());
    // 只有桌面主窗参与任务栏。单实例消息窗仍是工具窗，收进托盘时隐藏主窗即可移除任务栏按钮。
    const auto extended = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
    SetWindowLongPtrW(hwnd, GWL_EXSTYLE, (extended & ~WS_EX_TOOLWINDOW) | WS_EX_APPWINDOW);
    // 保留系统尺寸框样式以支持 Win+方向键和八向缩放，可见边框由 WM_NCCALCSIZE 移除。
    SetWindowSubclass(hwnd, desktopFrameProc, 1, reinterpret_cast<DWORD_PTR>(window));
    const auto style = GetWindowLongPtrW(hwnd, GWL_STYLE);
    SetWindowLongPtrW(hwnd, GWL_STYLE, (style & ~WS_CAPTION) | WS_THICKFRAME | WS_MINIMIZEBOX | WS_MAXIMIZEBOX | WS_SYSMENU);
    SetWindowPos(hwnd, nullptr, 0, 0, 0, 0, SWP_FRAMECHANGED | SWP_NOACTIVATE | SWP_NOZORDER | SWP_NOMOVE | SWP_NOSIZE);
    pb::prepareWindowCorners(hwnd);
}
