#pragma once
// 首屏图标、文字和打开方式的布局；可选显示最近的本地或远端位置。
#include "window_icon.hpp"
#include <algorithm>

namespace pb {
struct VaultLanding {
    RECT emblem{}, heading{}, description{}, actions{};
    bool recent{};

    VaultLanding() = default;
    VaultLanding(const VaultLanding&) = delete;
    VaultLanding& operator=(const VaultLanding&) = delete;

    // 前景在可操作区域居中。为最近位置的密码输入栏预留高度，高度不足时收紧图标与文字间距。
    void arrange(RECT content, int dpi, bool hasRecent) {
        recent = hasRecent;
        auto px = [dpi](int dip) { return MulDiv(dip, dpi, 96); };
        const int width = std::clamp<int>(content.right - content.left - px(32), 0, px(456));
        const int available = std::max<int>(0, content.bottom - content.top);
        const bool compact = available < px(205);
        const int footer = px(hasRecent ? 92 : 38);
        const int textHeight = px(compact ? 38 : 44), hintHeight = px(compact ? 28 : 42);
        const int textGap = px(compact ? 2 : 6), buttonGap = px(compact ? 6 : 12);
        const int fixed = textHeight + textGap + hintHeight + buttonGap + footer;
        const int iconGap = available >= fixed + px(48) ? px(18) : 0;
        const int size = std::clamp(available - fixed - iconGap, 0, std::min(width, px(112)));
        const int height = size + iconGap + fixed;
        const int cx = (content.left + content.right) / 2;
        const int top = content.top + std::max(0, (available - height) / 2);
        emblem = {cx - size / 2, top, cx - size / 2 + size, top + size};
        const int left = cx - width / 2, titleTop = emblem.bottom + iconGap;
        heading = {left, titleTop, left + width, titleTop + textHeight};
        description = {left, heading.bottom + textGap, left + width, heading.bottom + textGap + hintHeight};
        const int y = description.bottom + buttonGap;
        actions = {left, y, left + width, y + footer};
        icon.resize(size);
    }

    void drawEmblem(HDC dc, HICON fallback) const {
        if (!IsRectEmpty(&emblem)) DrawIconEx(dc, emblem.left, emblem.top, icon.get(fallback),
            emblem.right - emblem.left, emblem.bottom - emblem.top, 0, nullptr, DI_NORMAL);
    }

private:
    ui::SizedIcon icon{101};
};
}
