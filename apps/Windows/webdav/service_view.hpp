#pragma once
// 服务表单的绘制和原生控件共用布局。普通宽度上下排布，宽窗并列显示设置和连接地址。
#include "window_controls.hpp"
#include <array>

namespace pb::davhost {
struct ServiceView {
    RECT settings{}, links{}, settingsTitle{}, linksTitle{}, https{}, browse{}, action{}, exit{}, status{}, notice{};
    std::array<RECT, 5> labels{};
    std::array<RECT, 5> fields{};
    struct AddressRow { RECT name, address, copy, action; };
    RECT rows{}, scroll{};
    int draftSlot{-1};

    // 已保存地址和添加行共用四列，滚动条出现时所有行一起让出同样的宽度。
    AddressRow addressRow(int slot,const ui::Fonts& fonts) const {
        auto px=[&](int value){return fonts.px(value);};
        const int left=rows.left, right=IsRectEmpty(&scroll) ? rows.right : scroll.left-px(6);
        const int top=rows.top+slot*rowHeight, bottom=top+rowHeight-px(8);
        const int fieldTop=stacked ? top+px(26) : top;
        const int fieldLeft=stacked ? left : left+std::min(px(142),(right-left)/5);
        const RECT action{right-px(36),fieldTop,right,bottom};
        const int copyRight=action.left-px(6);
        const RECT copy{copyRight-px(36),fieldTop,copyRight,bottom};
        return {{left,top,stacked ? right : fieldLeft-px(8),stacked ? fieldTop-px(2) : bottom},
                {fieldLeft,fieldTop,copy.left-px(6),bottom},copy,action};
    }

    // 标签与输入框使用相同的列宽。错误说明仅在需要时参与排版，状态始终固定在页首。
    void arrange(RECT area, const ui::Fonts& fonts, int noticeHeight, bool editing, int addresses) {
        auto px = [&](int dip) { return fonts.px(dip); };
        const bool compact = area.bottom < px(580);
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
        // 两行共用同一条列线：地址和目录等宽，端口和浏览按钮左右对齐。
        field(2, left, fields[0].right, fields[0].bottom + rowGap);
        browse = {portLeft,fields[2].top,right,fields[2].bottom};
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
        const int barY=links.top+px(compact ? 4 : 8), barH=px(compact ? 24 : 30);
        linksTitle={linksLeft,barY,linksRight,barY+barH};
        const int listTop=linksTitle.bottom+px(compact ? 4 : 8);
        stacked=linksRight-linksLeft < px(520);
        // 窄列让 URL 独占一行。只安排完整行，更多地址通过列表自身的滚动条访问。
        rowHeight=fieldH+px(8)+(stacked ? px(26) : 0);
        const int bottomPad=px(compact ? 6 : 12);
        const int capacity=std::max(1,(int(area.bottom)-bottomPad*2-listTop)/rowHeight);
        visibleRows=std::min(capacity-int(editing),addresses);
        // 添加行固定在已有地址下方，滚动查看其他地址时仍可继续编辑。
        draftSlot=editing ? visibleRows : -1;
        rows={linksLeft,listTop,linksRight,listTop+(visibleRows+int(editing))*rowHeight};
        scroll={};
        if (visibleRows<addresses && visibleRows>0) {
            scroll={linksRight-GetSystemMetricsForDpi(SM_CXVSCROLL,fonts.dpi),listTop,linksRight,listTop+visibleRows*rowHeight};
        }
        links.bottom=rows.bottom+bottomPad;
    }
    int rowHeight{}, visibleRows{};
    bool stacked{};
};
}
