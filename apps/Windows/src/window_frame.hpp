#pragma once
// 主窗口与模态表单共用无边框标题区和原生按钮，系统负责拖动和鼠标捕获。
#include <windows.h>
#include <windowsx.h>
#include <commctrl.h>
#include <dwmapi.h>
#include <algorithm>

namespace pb {
// 以 96 DPI 逻辑像素预留独立的窗口控制区，业务控件从它下方的留白之后开始。
inline constexpr int captionHeight = 32, captionGap = 16, frameContentTop = captionHeight + captionGap;

// 每个模态会话只遮暗自己的宿主客户区，不读取底层像素，不占焦点，也不覆盖其他应用。
class ModalBackdrop {
    HWND owner_{}, shade_{};
    // 分层窗口首次合成时底色为黑。让后续擦除也使用纯黑，避免系统 STATIC 再刷成主题深灰。
    static ATOM shadeClass() {
        static const ATOM atom = [] {
            WNDCLASSW cls{};
            cls.lpfnWndProc = DefWindowProcW;
            cls.hInstance = GetModuleHandleW(nullptr);
            cls.hbrBackground = static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH));
            cls.lpszClassName = L"PBsyncModalBackdrop";
            return RegisterClassW(&cls);
        }();
        return atom;
    }

    static LRESULT CALLBACK trackOwner(HWND owner, UINT message, WPARAM w, LPARAM l, UINT_PTR id, DWORD_PTR data) {
        auto& backdrop = *reinterpret_cast<ModalBackdrop*>(data);
        if (message == WM_SIZE && w != SIZE_MINIMIZED) backdrop.fit();
        if (message == WM_NCDESTROY) {
            RemoveWindowSubclass(owner, trackOwner, id);
            backdrop.shade_ = nullptr;
        }
        return DefSubclassProc(owner, message, w, l);
    }
    void fit() const {
        RECT area{};
        GetClientRect(owner_, &area);
        SetWindowPos(shade_, HWND_TOP, 0, 0, area.right, area.bottom, SWP_SHOWWINDOW | SWP_NOACTIVATE);
    }
public:
    explicit ModalBackdrop(HWND owner) : owner_(owner) {
        const auto atom = shadeClass();
        if (!atom) return;
        shade_ = CreateWindowExW(WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE, MAKEINTATOM(atom), L"",
            WS_CHILD | WS_DISABLED, 0, 0, 0, 0, owner_, reinterpret_cast<HMENU>(741),
            GetModuleHandleW(nullptr), nullptr);
        if (!shade_) return;
        // 纯黑以固定透明度一次合成，浅色宿主保持原有的轻度变暗。
        if (SetLayeredWindowAttributes(shade_, 0, 24, LWA_ALPHA) &&
            SetWindowSubclass(owner_, trackOwner, reinterpret_cast<UINT_PTR>(this), reinterpret_cast<DWORD_PTR>(this))) {
            fit();
        } else {
            DestroyWindow(shade_);
            shade_ = nullptr;
        }
    }
    ModalBackdrop(const ModalBackdrop&) = delete;
    ModalBackdrop& operator=(const ModalBackdrop&) = delete;
    ~ModalBackdrop() {
        if (shade_) {
            RemoveWindowSubclass(owner_, trackOwner, reinterpret_cast<UINT_PTR>(this));
            DestroyWindow(shade_);
        }
    }
};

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

// 顶层窗口第一次显示就采用最终几何位置；支持独立边线属性的系统仍可绘制投影。
inline void prepareWindow(HWND window) {
    const BOOL disabled = TRUE;
    DwmSetWindowAttribute(window, DWMWA_TRANSITIONS_FORCEDISABLED, &disabled, sizeof(disabled));
    const COLORREF noBorder = DWMWA_COLOR_NONE;
    if (FAILED(DwmSetWindowAttribute(window, DWMWA_BORDER_COLOR, &noBorder, sizeof(noBorder)))) {
        const DWMNCRENDERINGPOLICY policy = DWMNCRP_DISABLED;
        DwmSetWindowAttribute(window, DWMWA_NCRENDERING_POLICY, &policy, sizeof(policy));
    }
}

// 激活切换只更新标题按钮。默认非客户区重绘会在客户区四周覆盖一圈系统缩放边框。
inline LRESULT activateFrame(HWND window, WPARAM active) {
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

// 标题按钮使用 Windows 的窗口字形；传入 CLR_INVALID 表示调用方已绘制普通态背景。
inline void paintCaptionButton(const DRAWITEMSTRUCT& item, bool hot, bool maximized, HFONT symbols, COLORREF paper, COLORREF ink, HBRUSH outline = nullptr) {
    bool pressed = (item.itemState & ODS_SELECTED) != 0;
    bool close = item.CtlID == SC_CLOSE;
    COLORREF bg = pressed ? (close ? RGB(196, 43, 28) : RGB(210, 210, 210))
        : hot ? (close ? RGB(232, 17, 35) : RGB(229, 229, 229)) : paper;
    HDC dc = item.hDC;
    auto saved = SaveDC(dc);
    if (bg != CLR_INVALID) {
        SetDCBrushColor(dc, bg);
        FillRect(dc, &item.rcItem, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
    }
    const wchar_t glyph = close ? L'\uE8BB' : item.CtlID == SC_MINIMIZE ? L'\uE921' : maximized ? L'\uE923' : L'\uE922';
    const bool active = hot || pressed || GetActiveWindow() == GetParent(item.hwndItem);
    SetTextColor(dc, close && (hot || pressed) ? RGB(255, 255, 255) : active ? ink : GetSysColor(COLOR_GRAYTEXT));
    SelectObject(dc, symbols);
    SetBkMode(dc, TRANSPARENT);
    RECT bounds = item.rcItem;
    DrawTextW(dc, &glyph, 1, &bounds, DT_SINGLELINE | DT_CENTER | DT_VCENTER | DT_NOPREFIX);
    // 标题按钮覆盖父窗口最外缘，各自补齐普通窗的一像素轮廓，最大化时内容仍能贴边。
    if (outline && !maximized) {
        RECT top{bounds.left, bounds.top, bounds.right, bounds.top + 1};
        FillRect(dc, &top, outline);
        if (close) {
            RECT right{bounds.right - 1, bounds.top, bounds.right, bounds.bottom};
            FillRect(dc, &right, outline);
        }
    }
    RestoreDC(dc, saved);
}
}
