#pragma once
// 服务表单的绘制和原生控件共用布局。普通宽度上下排布，宽窗并列显示设置和连接地址。
#include "window_controls.hpp"
#include <array>

namespace pb::davhost {
struct ServiceView {
    RECT settings{}, links{}, settingsTitle{}, linksTitle{}, https{}, browse{}, action{}, exit{}, status{}, notice{};
    std::array<RECT, 6> labels{}, fields{};
    RECT copy{};

    // 标签与输入框使用相同的列宽。错误说明仅在需要时参与排版，状态始终固定在页首。
    void arrange(RECT area, const ui::Fonts& fonts, int noticeHeight) {
        auto px = [&](int dip) { return fonts.px(dip); };
        const bool compact = area.bottom < px(550);
        const int margin = px(24), inner = px(compact ? 16 : 22);
        const int top = px(compact ? 95 : 102), gap = px(compact ? 10 : 14);
        const int fieldH = px(compact ? 29 : 36), labelH = px(compact ? 20 : 22);
        const int rowGap = px(compact ? 6 : 10), columnGap = px(16);
        const bool wide = area.right - 2 * margin >= px(960);
        status = {area.right-margin-px(100), px(frameContentTop+5), area.right-margin, px(frameContentTop+35)};
        settings = {margin, top, wide ? margin+(area.right-2*margin-gap)*56/100 : area.right-margin, 0};
        const int left = settings.left + inner, right = settings.right - inner;
        settingsTitle = {left, top + px(8), right - px(160), top + px(38)};
        https = {right - px(152), settingsTitle.top, right, settingsTitle.bottom};
        auto field = [&](size_t i, int x, int end, int y) {
            labels[i] = {x, y, end, y + labelH};
            fields[i] = {x, y + labelH + px(3), end, y + labelH + px(3) + fieldH};
        };
        const int first = settingsTitle.bottom + px(compact ? 1 : 4);
        const int portLeft = right - px(compact ? 90 : 108);
        field(0, left, portLeft-columnGap, first);
        field(1, portLeft, right, first);
        field(2, left, right, fields[0].bottom + rowGap);
        browse = fields[2];
        browse.left = right - px(74);
        fields[2].right = browse.left - px(8);
        int middle = (left + right - columnGap) / 2;
        field(3, left, middle, fields[2].bottom + rowGap);
        field(4, middle + columnGap, right, labels[3].top);
        const int y = fields[4].bottom + px(compact ? 12 : 16), buttonH = px(compact ? 32 : 36);
        action = {left, y, left + px(118), y + buttonH};
        exit = {right - px(88), y, right, y+buttonH};
        notice = {left, action.bottom + px(6), right, action.bottom + px(6) + noticeHeight};
        settings.bottom = (noticeHeight ? notice.bottom : action.bottom) + px(compact ? 10 : 16);
        links = {wide ? settings.right + gap : margin, wide ? top : settings.bottom + gap, area.right - margin, 0};
        const int linksLeft = links.left + inner, linksRight = links.right - inner;
        linksTitle = {linksLeft, links.top+px(8), linksRight, links.top + px(38)};
        const int linkY = linksTitle.bottom + px(3);
        // 侧栏较窄时标签放到上方，给保险库 URL 留出整行宽度。
        if (wide && linksRight - linksLeft < px(510)) {
            field(5, linksLeft, linksRight, linkY);
        } else {
            labels[5] = {linksLeft, linkY, linksLeft + px(84), linkY + fieldH};
            fields[5] = {labels[5].right, linkY, linksRight, linkY + fieldH};
        }
        copy = {linksRight - fieldH, fields[5].top, linksRight, fields[5].bottom};
        fields[5].right = copy.left - px(6);
        links.bottom = fields[5].bottom + px(compact ? 12 : 16);
    }
};
}
