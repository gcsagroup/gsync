#pragma once
// WebDAV 表单的原生控件外观。下拉列表、勾选状态、键盘导航和辅助功能继续由 Windows 管理。
#include "window_controls.hpp"
#include <cmath>

namespace pb::davhost {
inline constexpr COLORREF fieldSurface = RGB(248, 250, 249), fieldOutline = RGB(204, 218, 213);

// 中心点持续可见，外圈在 2.4 秒内平滑扩张、变淡、收回。关闭动画时仅绘制中心点。
inline void drawRunningDot(HDC dc, RECT slot, const ui::Fonts& fonts, bool animate) {
    const LONG x = (slot.left + slot.right) / 2, y = (slot.top + slot.bottom) / 2;
    auto disk = [&](int radius, COLORREF color) {
        ui::roundBox(dc, {x-radius, y-radius, x+radius, y+radius}, 2*radius, color, color);
    };
    if (animate) {
        const double phase = (GetTickCount64() % 2400) / 2400.0;
        const double breath = (1 - std::cos(6.283185307179586 * phase)) / 2;
        const auto halo = RGB(135 + int(63*breath), 204 + int(24*breath), 183 + int(35*breath));
        disk(fonts.px(6) + int(std::lround(fonts.px(4)*breath)), halo);
    }
    disk(fonts.px(4), ui::green);
}

struct FieldColors { COLORREF surface, outline; };
// 外框和原生编辑区从同一控件状态取色；只读网址仍允许选中、滚动和复制。
inline FieldColors fieldColors(HWND field, bool readOnly) {
    if (!IsWindowEnabled(field)) return {RGB(237, 240, 239), RGB(217, 224, 221)};
    if (readOnly) return {RGB(243, 247, 245), RGB(212, 224, 218)};
    return {ui::white, RGB(139, 157, 148)};
}

// 下拉列表收起时只绘制框内的文字和箭头，外框与其他输入框由父窗统一绘制。
inline LRESULT CALLBACK addressControlProc(HWND combo, UINT message, WPARAM w, LPARAM l, UINT_PTR, DWORD_PTR data) {
    if (message != WM_PAINT && message != WM_PRINTCLIENT) return DefSubclassProc(combo, message, w, l);
    const auto& fonts = *reinterpret_cast<const ui::Fonts*>(data);
    PAINTSTRUCT paint{};
    HDC dc = message == WM_PAINT ? BeginPaint(combo, &paint) : reinterpret_cast<HDC>(w);
    RECT r{};
    GetClientRect(combo, &r);
    const auto color = IsWindowEnabled(combo) ? ui::ink : ui::secondary;
    ui::fill(dc, r, fieldColors(combo, false).surface);
    RECT arrow{r.right - fonts.px(24), r.top, r.right, r.bottom};
    ui::draw(dc, L"\uE70D", arrow, fonts.captionSymbols, ui::secondary, DT_CENTER);
    r.right = arrow.left;
    ui::draw(dc, ui::textOf(combo), r, fonts.input, color);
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
