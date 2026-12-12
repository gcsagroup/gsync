#pragma once
// 两个 Windows 窗口共用字体、颜色、原生控件和 DPI 布局，所有句柄由所属窗口或主题管理。
#include "window_frame.hpp"
#include "window_shapes.hpp"
#include "window_text.hpp"
#include "vault.hpp"

namespace pb::ui {
constexpr COLORREF ink = RGB(23, 35, 38), secondary = RGB(83, 100, 103), soft = RGB(240, 244, 245);
constexpr COLORREF paper = RGB(253, 254, 254), border = RGB(224, 233, 233), tint = RGB(222, 241, 235);
constexpr COLORREF green = RGB(0, 110, 92), greenDark = RGB(0, 84, 71), white = RGB(255, 255, 255);

struct Theme {
    HBRUSH canvas = CreateSolidBrush(paper);
    HBRUSH input = CreateSolidBrush(white);
    ~Theme() { DeleteObject(canvas); DeleteObject(input); }
};

// 单个自绘控件在其物理像素大小的缓冲区合成背景和字形，结束绘制时一次提交。
// 保留原 DC 的逻辑坐标，兼容列表非首行和窗口截图；位图分配失败时仍可直接绘制。
class ControlPaintBuffer {
    HDC destination_, memory_{};
    HBITMAP bitmap_{};
    HGDIOBJ previous_{};
    RECT bounds_;
public:
    ControlPaintBuffer(HDC dc, RECT bounds) : destination_(dc), bounds_(bounds) {
        if (IsRectEmpty(&bounds_)) return;
        memory_ = CreateCompatibleDC(dc);
        if (!memory_) return;
        bitmap_ = CreateCompatibleBitmap(dc, bounds.right - bounds.left, bounds.bottom - bounds.top);
        if (bitmap_) {
            previous_ = SelectObject(memory_, bitmap_);
            SetWindowOrgEx(memory_, bounds.left, bounds.top, nullptr);
        }
    }
    ControlPaintBuffer(const ControlPaintBuffer&) = delete;
    ControlPaintBuffer& operator=(const ControlPaintBuffer&) = delete;
    HDC dc() const { return previous_ ? memory_ : destination_; }
    ~ControlPaintBuffer() {
        if (previous_) {
            BitBlt(destination_, bounds_.left, bounds_.top, bounds_.right - bounds_.left, bounds_.bottom - bounds_.top,
                   memory_, bounds_.left, bounds_.top, SRCCOPY);
            SelectObject(memory_, previous_);
        }
        if (bitmap_) DeleteObject(bitmap_);
        if (memory_) DeleteDC(memory_);
    }
};

inline void fill(HDC dc, RECT r, COLORREF color) {
    auto brush = CreateSolidBrush(color);
    FillRect(dc, &r, brush);
    DeleteObject(brush);
}

// 保留原生复选框的键盘和辅助功能，只自绘标题、轨道和滑块。
inline void drawToggle(HDC dc, RECT r, const Fonts& f, std::wstring_view text, bool on, bool disabled) {
    const int h=f.px(20), w=f.px(36), pad=f.px(3);
    const int y=(r.top+r.bottom-h)/2;
    RECT track{r.right-w-f.px(4),y,r.right-f.px(4),y+h};
    RECT label{r.left,r.top,track.left-f.px(10),r.bottom};
    draw(dc, text, label, f.bodyBold, disabled ? secondary : ink, DT_RIGHT);
    const auto tone = disabled ? RGB(184,193,190) : on ? green : RGB(117,130,127);
    roundBox(dc, track,h,tone,tone);
    const int size=h-2*pad, x=on ? track.right-pad-size : track.left+pad;
    roundBox(dc,{x,y+pad,x+size,y+pad+size},size,white,white);
}

// 显隐使用一对同尺寸的眼睛图标；斜线表示当前按钮执行隐藏操作。
inline void drawPasswordEye(HDC dc, RECT bounds, const Fonts& f, bool revealed, COLORREF tone) {
    Gdiplus::Graphics g(dc);
    shapes::configure(g);
    g.TranslateTransform((bounds.left + bounds.right) / 2.f, (bounds.top + bounds.bottom) / 2.f);
    g.ScaleTransform(f.dpi / 96.f, f.dpi / 96.f);
    Gdiplus::Pen pen(shapes::color(tone), 1.6f);
    Gdiplus::GraphicsPath eye;
    eye.AddBezier(-9.f, 0.f, -4.f, -8.f, 4.f, -8.f, 9.f, 0.f);
    eye.AddBezier(9.f, 0.f, 4.f, 8.f, -4.f, 8.f, -9.f, 0.f);
    eye.CloseFigure();
    g.DrawPath(&pen, &eye);
    g.DrawEllipse(&pen, -2.5f, -2.5f, 5.f, 5.f);
    if (revealed) g.DrawLine(&pen, -8.f, -8.f, 8.f, 8.f);
}

inline std::wstring textOf(HWND control) {
    auto length = GetWindowTextLengthW(control);
    std::wstring text(static_cast<size_t>(length) + 1, L'\0');
    text.resize(GetWindowTextW(control, text.data(), length + 1));
    return text;
}

inline HWND child(HWND parent, LPCWSTR cls, LPCWSTR text, DWORD style, int id, HFONT font, DWORD ext = 0) {
    auto window = CreateWindowExW(ext, cls, text, style, 0, 0, 0, 0, parent,
        reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), GetModuleHandleW(nullptr), nullptr);
    if (!window) throw Fault("无法创建 Windows 界面。");
    if (isCaptionButton(id) && !SetWindowSubclass(window, captionPointerProc, 1, 0))
        throw Fault("无法初始化窗口标题按钮。");
    SendMessageW(window, WM_SETFONT, reinterpret_cast<WPARAM>(font), FALSE);
    return window;
}

// 返回控件是否刚显示或改变了边界，供绘制宿主背景的按钮按新位置更新边角。
inline bool place(HWND window, int x, int y, int width, int height) {
    RECT prior{};
    GetWindowRect(window, &prior);
    MapWindowPoints(nullptr, GetParent(window), reinterpret_cast<POINT*>(&prior), 2);
    RECT next{x, y, x + std::max(0, width), y + std::max(0, height)};
    if (EqualRect(&prior, &next) && (GetWindowLongPtrW(window, GWL_STYLE) & WS_VISIBLE)) return false;
    // 子控件在最终位置一次显示，布局不能激活窗口或改变键盘导航顺序。
    return SetWindowPos(window, nullptr, x, y, next.right - x, next.bottom - y,
        SWP_NOACTIVATE | SWP_NOZORDER | SWP_SHOWWINDOW) != FALSE;
}

inline LRESULT send(HWND handle, UINT message, WPARAM left = 0, LPARAM right = 0) {
    return SendMessageW(handle, message, left, right);
}

}
