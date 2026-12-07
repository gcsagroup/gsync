#pragma once
// 两个 Windows 窗口共用字体、颜色、原生控件和 DPI 布局，所有句柄由所属窗口或主题管理。
#include "window_frame.hpp"
#include "vault.hpp"

namespace pb::ui {
constexpr COLORREF ink = RGB(23, 35, 38), secondary = RGB(83, 100, 103), soft = RGB(240, 244, 245);
constexpr COLORREF paper = RGB(253, 254, 254), border = RGB(224, 233, 233), tint = RGB(222, 241, 235);
constexpr COLORREF green = RGB(0, 110, 92), greenDark = RGB(0, 84, 71), white = RGB(255, 255, 255);

struct Fonts {
    HFONT body{}, bodyBold{}, small{}, title{}, brand{}, icons{}, featureIcons{}, captionSymbols{};
    int dpi = 96;
    int px(int logical) const { return MulDiv(logical, dpi, 96); }
    void set(int value) {
        destroy();
        dpi = value;
        body = make(15, FW_NORMAL);
        bodyBold = make(15, FW_SEMIBOLD);
        small = make(13, FW_NORMAL);
        title = make(32, FW_SEMIBOLD);
        brand = make(23, FW_SEMIBOLD);
        icons = make(17, FW_NORMAL, L"Segoe MDL2 Assets");
        featureIcons = make(24, FW_NORMAL, L"Segoe MDL2 Assets");
        captionSymbols = make(10, FW_NORMAL, L"Segoe MDL2 Assets");
    }
    HFONT make(int size, int weight, LPCWSTR family = L"Microsoft YaHei UI") const {
        return CreateFontW(-px(size), 0, 0, 0, weight, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
            CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH, family);
    }
    void destroy() {
        for (auto font : {body, bodyBold, small, title, brand, icons, featureIcons, captionSymbols}) if (font) DeleteObject(font);
    }
    ~Fonts() { destroy(); }
};

struct Theme {
    HBRUSH canvas = CreateSolidBrush(paper);
    HBRUSH input = CreateSolidBrush(white);
    HBRUSH outline = CreateSolidBrush(RGB(142, 166, 163));
    ~Theme() { DeleteObject(canvas); DeleteObject(input); DeleteObject(outline); }
};

inline void fill(HDC dc, RECT r, COLORREF color) {
    auto brush = CreateSolidBrush(color);
    FillRect(dc, &r, brush);
    DeleteObject(brush);
}

inline void roundBox(HDC dc, RECT r, int radius, COLORREF color, COLORREF outline) {
    auto pen = CreatePen(PS_SOLID, 1, outline);
    auto brush = CreateSolidBrush(color);
    auto oldPen = SelectObject(dc, pen), oldBrush = SelectObject(dc, brush);
    RoundRect(dc, r.left, r.top, r.right, r.bottom, radius, radius);
    SelectObject(dc, oldBrush);
    SelectObject(dc, oldPen);
    DeleteObject(brush);
    DeleteObject(pen);
}

inline void draw(HDC dc, std::wstring_view text, RECT r, HFONT font, COLORREF color, UINT alignment = DT_LEFT) {
    auto old = SelectObject(dc, font);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, color);
    DrawTextW(dc, text.data(), static_cast<int>(text.size()), &r,
        alignment | DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | DT_END_ELLIPSIS);
    SelectObject(dc, old);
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

inline void place(HWND window, int x, int y, int width, int height) {
    RECT prior{};
    GetWindowRect(window, &prior);
    MapWindowPoints(nullptr, GetParent(window), reinterpret_cast<POINT*>(&prior), 2);
    RECT next{x, y, x + std::max(0, width), y + std::max(0, height)};
    if (EqualRect(&prior, &next) && (GetWindowLongPtrW(window, GWL_STYLE) & WS_VISIBLE)) return;
    // 子控件在最终位置一次显示，布局不能激活窗口或改变键盘导航顺序。
    SetWindowPos(window, nullptr, x, y, next.right - x, next.bottom - y,
        SWP_NOACTIVATE | SWP_NOZORDER | SWP_SHOWWINDOW);
}

inline LRESULT send(HWND handle, UINT message, WPARAM left = 0, LPARAM right = 0) {
    return SendMessageW(handle, message, left, right);
}

}
