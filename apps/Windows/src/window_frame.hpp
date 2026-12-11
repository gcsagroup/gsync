#pragma once
// 主窗口与模态表单共用无边框标题区和原生按钮，系统负责拖动和鼠标捕获。
#include <windows.h>
#include <windowsx.h>
#include <commctrl.h>
#include <dwmapi.h>
#include <algorithm>
#include "window_text.hpp"

namespace pb {
// 以 96 DPI 逻辑像素预留独立的窗口控制区，业务控件从它下方的留白之后开始。
inline constexpr int captionHeight = 32, captionGap = 16, frameContentTop = captionHeight + captionGap;
inline constexpr int captionButtonWidth = 46;

// 两个主窗体从右边缘逐个放置按钮。先换算单个宽度，避免分数缩放时相邻按钮重叠一个像素。
inline void layoutCaptionButtons(int right, const ui::Fonts& fonts, auto placeButton) {
    const int width = fonts.px(captionButtonWidth), height = fonts.px(captionHeight);
    for (int id : {SC_CLOSE, SC_MAXIMIZE, SC_MINIMIZE}) {
        placeButton(id, RECT{right - width, 0, right, height});
        right -= width;
    }
}

// 先由 Windows 选择初始显示器和位置，然后在首次显示前去掉系统标题栏。
inline bool prepareMainFrame(HWND window) {
    const auto style = GetWindowLongPtrW(window, GWL_STYLE);
    // 创建可调整大小的标准窗口时，Windows 可能会附加凸起边缘，切换客户区时一并移除。
    const auto extended = GetWindowLongPtrW(window, GWL_EXSTYLE);
    if (extended & WS_EX_WINDOWEDGE)
        SetWindowLongPtrW(window, GWL_EXSTYLE, extended & ~WS_EX_WINDOWEDGE);
    return SetWindowLongPtrW(window, GWL_STYLE, (style & ~WS_CAPTION) | WS_POPUP) &&
        SetWindowPos(window, nullptr, 0, 0, 0, 0, SWP_FRAMECHANGED | SWP_NOACTIVATE | SWP_NOZORDER | SWP_NOMOVE | SWP_NOSIZE);
}

// 无边框全屏也须采用直角。普通窗口的分屏、远程显示及合成质量由 Windows 管理。
inline bool squareWindow(HWND window,const RECT& bounds) {
    if (IsZoomed(window)) return true;
    MONITORINFO monitor{sizeof(monitor),{},{},0};
    return GetMonitorInfoW(MonitorFromWindow(window,MONITOR_DEFAULTTONEAREST),&monitor)
        && bounds.left<=monitor.rcMonitor.left && bounds.top<=monitor.rcMonitor.top
        && bounds.right>=monitor.rcMonitor.right && bounds.bottom>=monitor.rcMonitor.bottom;
}

// 将边缘交给桌面合成器与实际背景混合。像素区域及 GDI 描边会把圆弧量化成台阶。
inline void updateWindowCorners(HWND window) {
    RECT bounds{};
    if (IsIconic(window) || !GetWindowRect(window,&bounds) || IsRectEmpty(&bounds)) return;
    const auto desired = squareWindow(window,bounds) ? DWMWCP_DONOTROUND : DWMWCP_ROUND;
    DWM_WINDOW_CORNER_PREFERENCE current{};
    if (SUCCEEDED(DwmGetWindowAttribute(window,DWMWA_WINDOW_CORNER_PREFERENCE,&current,sizeof(current))) && current == desired) return;
    // 旧系统不支持此属性时使用系统外框；不要退回到逐像素裁切。
    DwmSetWindowAttribute(window,DWMWA_WINDOW_CORNER_PREFERENCE,&desired,sizeof(desired));
}

inline LRESULT CALLBACK windowCornersProc(HWND window,UINT message,WPARAM w,LPARAM l,UINT_PTR,DWORD_PTR) {
    const auto result=DefSubclassProc(window,message,w,l);
    if (message==WM_DPICHANGED || message==WM_DISPLAYCHANGE || message==WM_DWMCOMPOSITIONCHANGED ||
        (message==WM_WINDOWPOSCHANGED && (reinterpret_cast<WINDOWPOS*>(l)->flags & (SWP_NOMOVE|SWP_NOSIZE))!=(SWP_NOMOVE|SWP_NOSIZE)))
        updateWindowCorners(window);
    return result;
}

// 自绘无边框窗口和带系统标题栏的向导共用显示状态处理。
inline void prepareWindowCorners(HWND window) {
    SetWindowSubclass(window,windowCornersProc,1,0);
    updateWindowCorners(window);
}

// 顶层窗口在首次显示前设置边框，并跟随尺寸、显示器和 DPI 变化更新轮廓。
inline void prepareWindow(HWND window) {
    const BOOL disabled = TRUE;
    DwmSetWindowAttribute(window, DWMWA_TRANSITIONS_FORCEDISABLED, &disabled, sizeof(disabled));
    const DWMNCRENDERINGPOLICY policy = DWMNCRP_ENABLED;
    DwmSetWindowAttribute(window, DWMWA_NCRENDERING_POLICY, &policy, sizeof(policy));
    prepareWindowCorners(window);
}

// 激活切换只更新标题按钮。默认非客户区重绘会在客户区四周覆盖一圈系统缩放边框。
inline LRESULT activateFrame(HWND window, WPARAM active, int& hotCaption) {
    // 弹窗接管输入时可能收不到最后一次鼠标离开，不能把红色悬停留在宿主窗口。
    if (!active) hotCaption = 0;
    for (int id : {SC_MINIMIZE, SC_MAXIMIZE, SC_CLOSE})
        if (auto button = GetDlgItem(window, id)) InvalidateRect(button, nullptr, FALSE);
    return DefWindowProcW(window, WM_NCACTIVATE, active, -1);
}

// 全窗口都是客户区，最大化必须显式对齐当前显示器工作区，避免覆盖任务栏。
inline void mainWindowLimits(HWND window, MINMAXINFO& limits, int minimumWidth, int minimumHeight) {
    MONITORINFO info{sizeof(MONITORINFO), {}, {}, 0};
    if (GetMonitorInfoW(MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST), &info)) {
        const auto& work = info.rcWork;
        limits.ptMaxPosition = {work.left - info.rcMonitor.left, work.top - info.rcMonitor.top};
        limits.ptMaxSize = {work.right - work.left, work.bottom - work.top};
        minimumWidth = std::min<int>(minimumWidth, limits.ptMaxSize.x);
        minimumHeight = std::min<int>(minimumHeight, limits.ptMaxSize.y);
    }
    limits.ptMinTrackSize = {minimumWidth, minimumHeight};
}

inline int captionCommand(WPARAM hit) {
    switch (hit) {
    case HTMINBUTTON: return SC_MINIMIZE;
    case HTMAXBUTTON: return SC_MAXIMIZE;
    case HTCLOSE: return SC_CLOSE;
    default: return 0;
    }
}

inline bool isCaptionButton(int id) {
    return id == SC_MINIMIZE || id == SC_MAXIMIZE || id == SC_CLOSE;
}

// 指针命中交给宿主统一决定拖边和系统按钮区域；按下后的捕获、释放及辅助功能仍由 BUTTON 处理。
inline LRESULT CALLBACK captionPointerProc(HWND button, UINT message, WPARAM w, LPARAM l, UINT_PTR, DWORD_PTR) {
    if (message == WM_NCHITTEST) return HTTRANSPARENT;
    return DefSubclassProc(button, message, w, l);
}

// 命中测试使用按钮的真实边界；标题区可拖动，普通输入控件继续接收客户区消息。
inline LRESULT captionHitTest(HWND window, POINT pt, int dragHeight) {
    auto child = ChildWindowFromPointEx(window, pt, CWP_SKIPINVISIBLE | CWP_SKIPTRANSPARENT);
    if (child && child != window) {
        switch (GetDlgCtrlID(child)) {
        case SC_MINIMIZE: return HTMINBUTTON;
        case SC_MAXIMIZE: return HTMAXBUTTON;
        case SC_CLOSE: return HTCLOSE;
        default: return HTCLIENT;
        }
    }
    return pt.y < dragHeight ? HTCAPTION : HTCLIENT;
}

// 只重绘悬停状态发生变化的按钮，离开非客户区时恢复原色。
inline void hoverCaptionButton(HWND window, int& previous, int id) {
    if (id == previous) return;
    if (previous) InvalidateRect(GetDlgItem(window, previous), nullptr, FALSE);
    previous = id;
    if (id) {
        InvalidateRect(GetDlgItem(window, id), nullptr, FALSE);
        TRACKMOUSEEVENT tracking{sizeof(TRACKMOUSEEVENT), TME_NONCLIENT | TME_LEAVE, window, 0};
        TrackMouseEvent(&tracking);
    }
}

// 由真实按钮处理按压与释放；用户拖出关闭按钮再松开时应取消点击。
inline bool pressCaptionButton(HWND window, WPARAM hit, LPARAM location) {
    int id = captionCommand(hit);
    auto button = id ? GetDlgItem(window, id) : nullptr;
    if (!button) return false;
    POINT pt{GET_X_LPARAM(location), GET_Y_LPARAM(location)};
    ScreenToClient(button, &pt);
    SendMessageW(button, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(pt.x, pt.y));
    return true;
}

// 只保留系统缩放边缘的鼠标命中范围，无需绘制可见边框。
inline SIZE mainResizeBorder(HWND window, int dpi) {
    if (IsZoomed(window)) return {};
    const int padding = GetSystemMetricsForDpi(SM_CXPADDEDBORDER, dpi);
    return {GetSystemMetricsForDpi(SM_CXSIZEFRAME, dpi) + padding,
            GetSystemMetricsForDpi(SM_CYSIZEFRAME, dpi) + padding};
}

// 按当前 DPI 区分八向缩放、拖动区域和业务控件；最大化按钮向系统报告 HTMAXBUTTON。
inline LRESULT mainFrameHitTest(HWND window, LPARAM location, int sidebarWidth, int dpi) {
    POINT pt{GET_X_LPARAM(location), GET_Y_LPARAM(location)};
    ScreenToClient(window, &pt);
    RECT client{};
    GetClientRect(window, &client);
    if (!PtInRect(&client, pt)) return HTNOWHERE;
    const auto edge = mainResizeBorder(window, dpi);
    const auto hit = captionHitTest(window, pt, MulDiv(pt.x < sidebarWidth ? 68 : frameContentTop, dpi, 96));
    // 还原时仅留按钮最外沿供拖边；最大化时关闭按钮可从屏幕右上角直接点击。
    const int rim = IsZoomed(window) ? 0 : MulDiv(2, dpi, 96);
    if (captionCommand(hit) && pt.y >= rim && pt.x < client.right - rim) return hit;
    bool left = pt.x < edge.cx, right = pt.x >= client.right - edge.cx;
    if (pt.y < edge.cy) return left ? HTTOPLEFT : right ? HTTOPRIGHT : HTTOP;
    if (pt.y >= client.bottom - edge.cy) return left ? HTBOTTOMLEFT : right ? HTBOTTOMRIGHT : HTBOTTOM;
    if (left) return HTLEFT;
    if (right) return HTRIGHT;
    return hit;
}

// 标题栏共用中性前景。关闭图标按物理像素居中，两条对角线在交点取相同覆盖率。
inline constexpr COLORREF captionInk=RGB(31,31,31);
inline void drawCloseGlyph(HDC dc, RECT bounds, int dpi, COLORREF tone) {
    const int size=std::max(1,MulDiv(10,dpi,96));
    const int left=bounds.left+(bounds.right-bounds.left-size)/2;
    const int top=bounds.top+(bounds.bottom-bounds.top-size)/2;
    Gdiplus::Graphics graphics(dc);
    Gdiplus::SolidBrush brush(ui::shapes::color(tone));
    // 96 DPI 下对角线为实色，相邻像素覆盖四分之一；高 DPI 加宽线芯，边缘仍平滑过渡。
    const float halfWidth=.75f*dpi/96.f;
    for (int y=0;y<size;++y) {
        for (int x=0;x<size;++x) {
            const int distance=std::min(std::abs(x-y),std::abs(size-1-x-y));
            const float coverage=std::clamp(halfWidth+.5f-distance,0.f,1.f);
            if (coverage==0.f) continue;
            brush.SetColor(Gdiplus::Color(static_cast<BYTE>(coverage*255+.5f),
                                          GetRValue(tone),GetGValue(tone),GetBValue(tone)));
            graphics.FillRectangle(&brush,left+x,top+y,1,1);
        }
    }
}

// 自绘标题按钮沿用宿主 DPI 和激活状态；传入 CLR_INVALID 表示调用方已绘制普通态背景。
inline void paintCaptionButton(const DRAWITEMSTRUCT& item, bool hot, bool maximized, const ui::Fonts& fonts, COLORREF paper) {
    const HWND owner = GetParent(item.hwndItem);
    const bool interactive = (!owner || IsWindowEnabled(owner)) && !(item.itemState & ODS_DISABLED);
    hot = hot && interactive;
    const bool pressed = interactive && (item.itemState & ODS_SELECTED);
    bool close = item.CtlID == SC_CLOSE;
    COLORREF bg = pressed ? (close ? RGB(196, 43, 28) : RGB(210, 210, 210))
        : hot ? (close ? RGB(232, 17, 35) : RGB(229, 229, 229)) : paper;
    HDC dc = item.hDC;
    auto saved = SaveDC(dc);
    if (bg != CLR_INVALID) {
        SetDCBrushColor(dc, bg);
        FillRect(dc, &item.rcItem, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
    }
    // 三个按钮普通态共用标题栏前景色；弹窗接管焦点时，父窗残留的热区不会单独改变关闭图标。
    const auto tone = close && (hot || pressed) ? RGB(255, 255, 255) : captionInk;
    RECT bounds = item.rcItem;
    if (close) {
        drawCloseGlyph(dc, bounds, fonts.dpi, tone);
    } else {
        const wchar_t glyph = item.CtlID == SC_MINIMIZE ? L'\uE921' : maximized ? L'\uE923' : L'\uE922';
        SetTextColor(dc, tone);
        SelectObject(dc, fonts.captionSymbols);
        SetBkMode(dc, TRANSPARENT);
        DrawTextW(dc, &glyph, 1, &bounds, DT_SINGLELINE | DT_CENTER | DT_VCENTER | DT_NOPREFIX);
    }
    RestoreDC(dc, saved);
}
}
