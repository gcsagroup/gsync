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
    RECT toggle{}, browser{}, browserIcon{}, browserTitle{}, browserStatus{}, pair{};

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
        const bool pairBelow = width < px(320);
        const int browserHeight = px(pairBelow ? (tight ? 84 : 106) : stacked ? (tight ? 62 : 72) : 96);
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
        const int pad = px(stacked ? 14 : 22);
        const int size = px(tight ? 28 : stacked ? 34 : 44);
        const int iconTop = pairBelow ? y+px(tight ? 7 : 12) : y+(browserHeight-size)/2;
        browserIcon = {area.left+pad, iconTop, area.left+pad+size, iconTop+size};
        const int pairWidth = std::min(px(140), std::max(0, width-2*pad));
        const int pairX = pairBelow ? area.left+pad : area.right-pad-pairWidth;
        const int pairHeight = px(tight ? 32 : 36);
        const int pairY = pairBelow ? browser.bottom-px(7)-pairHeight : y+(browserHeight-pairHeight)/2;
        pair = {pairX,pairY,pairX+pairWidth,pairY+pairHeight};
        const int label = browserIcon.right + px(12);
        const int labelRight = pairBelow ? area.right-pad : pair.left-px(10);
        browserTitle = {label,iconTop-px(3),labelRight,iconTop+px(stacked ? 19 : 24)};
        browserStatus = {label,browserTitle.bottom,labelRight,
            std::min<LONG>(browserTitle.bottom+px(23), pairBelow ? pair.top-px(2) : browser.bottom)};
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
        const int saved = SaveDC(dc);
        SelectObject(dc, f.small);
        SetTextColor(dc, failed || connected ? tone : secondary);
        SetBkMode(dc, TRANSPARENT);
        DrawTextW(dc, status.c_str(), -1, &text, DT_WORDBREAK | DT_END_ELLIPSIS | DT_NOPREFIX);
        RestoreDC(dc, saved);
    }

    void drawBrowser(HDC dc, const Fonts& f, const std::wstring& status) const {
        roundBox(dc, browser, f.px(22), white, border);
        roundBox(dc, browserIcon, f.px(15), RGB(226,240,244), RGB(226,240,244));
        draw(dc, L"\uE774", browserIcon, f.featureIcons, RGB(46,103,123), DT_CENTER);
        draw(dc, L"浏览器收藏夹", browserTitle, f.bodyBold, ink);
        draw(dc, status, browserStatus, f.small, secondary);
    }
};
}
