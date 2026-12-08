#pragma once
// 同步页的响应式坐标由绘制、按钮布局和后台状态局部刷新共同使用。此处不访问网络或保险库。
#include "window_controls.hpp"
#include <array>

namespace pb::ui {
struct SyncSpaceCard {
    RECT surface{}, icon{}, title{}, status{}, connect{}, sync{};
};

struct SyncView {
    std::array<SyncSpaceCard, 2> cards{};
    RECT toggle{}, browser{}, browserTitle{};
    std::array<RECT, 3> browserCards{}, browserStatus{}, pair{};

    void arrange(RECT area, const Fonts& fonts) {
        auto px = [&](int n) { return fonts.px(n); };
        const int width = std::max<int>(0, area.right - area.left);
        const bool stacked = width < px(560);
        const bool tight = stacked && area.bottom - area.top < px(395);
        const bool wrapToggle = width < px(305);
        const int toggleWidth = std::min(width, px(129));
        const int toggleX = wrapToggle ? area.left : area.right - toggleWidth;
        const int toggleY = area.top + px(wrapToggle ? (tight ? 35 : 41) : 3);
        toggle = {toggleX, toggleY, toggleX + toggleWidth, toggleY + px(34)};
        const int top = area.top + px(wrapToggle ? (tight ? 74 : 87) : (tight ? 52 : 64));
        const int gap = px(tight ? 6 : stacked ? 10 : 16);
        const int browserHeight = px(tight ? 101 : 132);
        const int rows = stacked ? 2 : 1;
        const int height = std::clamp<int>((area.bottom - top - rows * gap - browserHeight) / rows,
                                          px(76), px(stacked ? 126 : 174));
        const int column = stacked ? width : (width - gap) / 2;
        for (int i = 0; i < 2; ++i) {
            auto& c = cards[i];
            const int x = area.left + (stacked ? 0 : i * (column + gap));
            const int y = top + (stacked ? i * (height + gap) : 0);
            const int right = !stacked && i == 0 ? x + column : area.right;
            const bool compact = height < px(116);
            const int pad = px(compact ? 10 : stacked ? 14 : 22);
            const int iconSize = px(compact ? 30 : 44);
            const int iconTop = y + px(compact ? 7 : stacked ? 13 : 22);
            c.surface = {x, y, right, y + height};
            c.icon = {x+pad, iconTop, x+pad+iconSize, iconTop+iconSize};
            const int label = c.icon.right + px(compact ? 9 : 14);
            c.title = {label, iconTop - px(3), right-pad, iconTop + px(compact ? 16 : 29)};
            const int buttonH = px(compact ? 28 : 36);
            const int buttonY = c.surface.bottom - px(compact ? 5 : stacked ? 12 : 20) - buttonH;
            c.status = {label, c.title.bottom, right-pad, std::min<LONG>(buttonY - px(2), c.title.bottom + px(40))};
            const int buttonGap = px(8), free = std::max<int>(0, right-x-2*pad-buttonGap);
            const int connectW = std::min(px(124), free*55/100);
            c.connect = {x+pad, buttonY, x+pad+connectW, buttonY+buttonH};
            c.sync = {c.connect.right+buttonGap, buttonY, c.connect.right+buttonGap+std::min(px(100),free-connectW), buttonY+buttonH};
        }
        const int y = cards.back().surface.bottom + gap;
        browser = {area.left, y, area.right, y + browserHeight};
        // 同一组按钮坐标也用于绘制各自的状态，三个浏览器始终分别可选。
        const int inset = px(tight ? 4 : 8), spacing = px(6);
        const int inner = std::max(0, width - 2 * spacing);
        browserTitle = {area.left, y, area.right, y + px(24)};
        for (int i = 0; i < 3; ++i) {
            const auto x = area.left + inner * i / 3 + i * spacing;
            const auto right = area.left + inner * (i+1) / 3 + i * spacing;
            browserCards[i] = {x, browserTitle.bottom + px(3), right, browser.bottom};
            const auto buttonY = browserCards[i].top + inset;
            pair[i] = {x + inset, buttonY, right - inset, buttonY + px(tight ? 29 : 35)};
            browserStatus[i] = {x + inset, pair[i].bottom + px(3), right - inset, browser.bottom - px(2)};
        }
    }

    // 状态文字直接取自对应空间；颜色区分连接、等待和同步错误，状态变化仅重绘该区域。
    static void drawSpace(HDC dc, const SyncSpaceCard& c, const Fonts& f, bool bookmarks,
                          const std::wstring& status, bool connected, bool failed) {
        const bool compact = c.icon.bottom - c.icon.top < f.px(40);
        roundBox(dc, c.surface, f.px(22), white, border);
        roundBox(dc, c.icon, f.px(15), bookmarks ? tint : RGB(233,235,248), bookmarks ? tint : RGB(233,235,248));
        draw(dc, bookmarks ? L"\uE734" : L"\uE72E", c.icon, compact ? f.icons : f.featureIcons,
             bookmarks ? green : RGB(76,82,135), DT_CENTER);
        draw(dc, bookmarks ? L"收藏夹" : L"密码库", c.title, compact ? f.bodyBold : f.brand, ink);
        const int dot = f.px(7), y = c.status.top + std::max(0, (std::min<int>(c.status.bottom-c.status.top,f.px(22))-dot)/2);
        const auto tone = failed ? RGB(163,69,44) : connected ? green : RGB(115,129,132);
        roundBox(dc, {c.status.left,y,c.status.left+dot,y+dot}, dot,tone,tone);
        RECT text = c.status;
        text.left += dot + f.px(6);
        drawTextBlock(dc, status, text, f.small, failed || connected ? tone : secondary, DT_WORDBREAK);
    }

    void drawBrowser(HDC dc, const Fonts& f, const std::array<std::wstring, 3>& status) const {
        draw(dc, L"浏览器收藏夹 · 首次连接会合并双方书签", browserTitle, f.bodyBold, ink);
        for (size_t i = 0; i < status.size(); ++i) {
            roundBox(dc, browserCards[i], f.px(15), white, border);
            drawTextBlock(dc, status[i], browserStatus[i], f.small, secondary, DT_CENTER | DT_WORDBREAK);
        }
    }
};
}
