#pragma once
// WebDAV 表单的原生控件外观。下拉列表、勾选状态、键盘导航和辅助功能继续由 Windows 管理。
#include "window_controls.hpp"

namespace pb::davhost {
inline constexpr COLORREF fieldSurface = RGB(248, 250, 249), fieldOutline = RGB(204, 218, 213);

// 下拉列表收起时只绘制框内的文字和箭头，外框与其他输入框由父窗统一绘制。
inline LRESULT CALLBACK addressControlProc(HWND combo, UINT message, WPARAM w, LPARAM l, UINT_PTR, DWORD_PTR data) {
    if (message != WM_PAINT && message != WM_PRINTCLIENT) return DefSubclassProc(combo, message, w, l);
    const auto& fonts = *reinterpret_cast<const ui::Fonts*>(data);
    PAINTSTRUCT paint{};
    HDC dc = message == WM_PAINT ? BeginPaint(combo, &paint) : reinterpret_cast<HDC>(w);
    RECT r{};
    GetClientRect(combo, &r);
    const auto color = IsWindowEnabled(combo) ? ui::ink : ui::secondary;
    ui::fill(dc, r, fieldSurface);
    RECT arrow{r.right - fonts.px(24), r.top, r.right, r.bottom};
    ui::draw(dc, L"\uE70D", arrow, fonts.captionSymbols, ui::secondary, DT_CENTER);
    r.right = arrow.left;
    ui::draw(dc, ui::textOf(combo), r, fonts.body, color);
    if (message == WM_PAINT) EndPaint(combo, &paint);
    return 0;
}

// 只接管复选框绘制，点击文字或滑块、按空格、屏幕阅读器读取的仍是同一 HTTPS 选项。
inline void drawHttpsOption(const NMCUSTOMDRAW& item, const ui::Fonts& fonts) {
    RECT label = item.rc;
    const bool on = SendMessageW(item.hdr.hwndFrom, BM_GETCHECK, 0, 0) == BST_CHECKED;
    ui::fill(item.hdc, label, ui::white);
    ui::drawToggle(item.hdc, label, fonts, L"启用 HTTPS", on, !IsWindowEnabled(item.hdr.hwndFrom));
    if ((item.uItemState & CDIS_FOCUS) && !(SendMessageW(item.hdr.hwndFrom, WM_QUERYUISTATE, 0, 0) & UISF_HIDEFOCUS))
        DrawFocusRect(item.hdc, &label);
}
}
