#pragma once
// 模态表单的自绘外观。输入、按钮状态、默认操作和辅助功能仍由原生子控件管理。
#include "window_controls.hpp"
#include <uxtheme.h>
#include <vsstyle.h>

namespace pb::ui {
// 系统主题提供勾选框的尺寸和状态图形，文字与表单共用排版；经典主题使用系统复选框图形。
inline void paintFormCheck(const NMCUSTOMDRAW& item, const Fonts& fonts, std::wstring_view label) {
    const auto button = item.hdr.hwndFrom;
    const bool checked = send(button, BM_GETCHECK) == BST_CHECKED;
    const bool disabled = !IsWindowEnabled(button);
    const bool pressed = item.uItemState & CDIS_SELECTED;
    const bool hot = item.uItemState & CDIS_HOT;
    int state = disabled ? CBS_UNCHECKEDDISABLED : pressed ? CBS_UNCHECKEDPRESSED :
                hot ? CBS_UNCHECKEDHOT : CBS_UNCHECKEDNORMAL;
    if (checked) state += CBS_CHECKEDNORMAL - CBS_UNCHECKEDNORMAL;
    const auto theme = GetWindowTheme(button);
    SIZE size{fonts.px(13), fonts.px(13)};
    SIZE themed{};
    if (theme && SUCCEEDED(GetThemePartSize(theme, item.hdc, BP_CHECKBOX, state, nullptr, TS_TRUE, &themed)))
        size = themed;
    const auto top = (item.rc.top + item.rc.bottom - size.cy) / 2;
    RECT box{item.rc.left, top, item.rc.left + size.cx, top + size.cy};
    fill(item.hdc, item.rc, paper);
    if (!theme || FAILED(DrawThemeBackground(theme, item.hdc, BP_CHECKBOX, state, &box, nullptr))) {
        DrawFrameControl(item.hdc, &box, DFC_BUTTON, DFCS_BUTTONCHECK | (checked ? DFCS_CHECKED : 0) |
                         (disabled ? DFCS_INACTIVE : 0) | (pressed ? DFCS_PUSHED : 0));
    }
    RECT text = item.rc;
    text.left = box.right + fonts.px(4);
    draw(item.hdc, label, text, fonts.body, disabled ? secondary : ink);
}
}
