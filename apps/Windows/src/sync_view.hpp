#pragma once
// 同步页的响应式坐标由绘制、按钮布局和后台状态局部刷新共同使用。此处不访问网络或保险库。
#include "window_controls.hpp"
#include <array>

namespace pb::ui {
// 连接页只显示当前保险库和每个浏览器的配对状态。
struct SyncView {
    RECT heading{}, location{}, connect{}, browser{}, browserTitle{};
    std::array<RECT, 3> browserCards{}, browserStatus{}, pair{};

    void arrange(RECT area, const Fonts& fonts) {
        auto px = [&](int n) { return fonts.px(n); };
        const int width = std::max<int>(0, area.right - area.left);
        const bool tight = area.bottom - area.top < px(395);
        heading = {area.left, area.top+px(62), area.right, area.top+px(88)};
        location = {area.left, heading.bottom, area.right, heading.bottom+px(52)};
        connect = {area.left,location.bottom,area.left+px(138),location.bottom+px(36)};
        const int y = connect.bottom+px(32);
        browser = {area.left, y, area.right, y+px(tight ? 101 : 132)};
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

    void drawBrowser(HDC dc, const Fonts& f, const std::array<std::wstring, 3>& status) const {
        draw(dc, L"浏览器收藏夹 · 首次连接会合并双方书签", browserTitle, f.bodyBold, ink);
        for (size_t i = 0; i < status.size(); ++i) {
            roundBox(dc, browserCards[i], f.px(15), white, border);
            drawTextBlock(dc, status[i], browserStatus[i], f.small, secondary, DT_CENTER | DT_WORDBREAK);
        }
    }
};
}
