#pragma once
// 收藏夹和密码库的锁定、首次连接页共用布局与背景；仅管理显示资源，不持有保险库内容。
#include <windows.h>
#include <commctrl.h>
#include <algorithm>

namespace pb {
struct VaultLanding {
    RECT emblem{}, heading{}, description{}, primary{}, alternative{};
    bool local{};

    VaultLanding() = default;
    VaultLanding(const VaultLanding&) = delete;
    VaultLanding& operator=(const VaultLanding&) = delete;
    ~VaultLanding() { if (icon) DestroyIcon(icon); }

    // 前景在可操作区域居中。宽度不足时按钮换行，高度不足时先收紧图标和文字间距。
    void arrange(RECT content, int dpi, bool hasLocalCopy, int alternativeWidth) {
        local = hasLocalCopy;
        auto px = [dpi](int dip) { return MulDiv(dip, dpi, 96); };
        const int width = std::clamp<int>(content.right - content.left - px(32), 0, px(456));
        const int action = std::min(px(160), width), other = std::min(px(alternativeWidth), width);
        const bool stack = other && action + px(12) + other > width;
        const int available = std::max<int>(0, content.bottom - content.top);
        const bool compact = available < px(stack ? 250 : 200);
        const int actionHeight = px(compact ? 34 : 42), rowGap = px(compact ? 6 : 8);
        const int footer = stack ? 2 * actionHeight + rowGap : actionHeight;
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
        const int actionsWidth = action + (other && !stack ? px(12) + other : 0);
        const int x = cx - actionsWidth / 2, y = description.bottom + buttonGap;
        primary = {x, y, x + action, y + actionHeight};
        const int otherLeft = stack ? cx - other / 2 : primary.right + px(12);
        const int otherTop = stack ? primary.bottom + rowGap : primary.top;
        alternative = {otherLeft, otherTop, otherLeft + other, otherTop + actionHeight};
        if (size && size != iconSize) {
            // 从 EXE 的多分辨率锁图标选择合适的图层，避免放大侧栏用的小图。
            HICON next{};
            if (SUCCEEDED(LoadIconWithScaleDown(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(101), size, size, &next))) {
                if (icon) DestroyIcon(icon);
                icon = next;
                iconSize = size;
            }
        }
    }

    void drawEmblem(HDC dc, HICON fallback) const {
        if (!IsRectEmpty(&emblem)) DrawIconEx(dc, emblem.left, emblem.top, icon ? icon : fallback,
            emblem.right - emblem.left, emblem.bottom - emblem.top, 0, nullptr, DI_NORMAL);
    }

private:
    HICON icon{};
    int iconSize{};
};
}
