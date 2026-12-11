#pragma once
// 首次使用页面的布局，以及两个未解锁页面共用的打开、新建、WebDAV 按钮外观。
#include "window_controls.hpp"
#include <array>

namespace pb::ui {
struct VaultStartView {
    enum class CardStyle { tile, row, shortcut };
    struct Choice { const wchar_t* icon; const wchar_t* detail; };
    static constexpr std::array<Choice, 3> choices{{
        {L"\uE8E5", L"选择本地 .pbsync 文件"},
        {L"\uE710", L"创建本地加密文件"},
        {L"\uE774", L"访问服务器上的保险库"}
    }};
    std::array<RECT, choices.size()> cards{};
    RECT heading{}, feedback{};
    bool stacked{};

    // 三卡共用一个取整后的物理宽度；窄窗同时切成等高的行。操作失败时在卡片下方显示反馈。
    void arrange(RECT frame, const Fonts& f, bool message) {
        const auto px = [&](int n) { return f.px(n); };
        const int available = std::max<int>(0, frame.right - frame.left - 2*px(24));
        stacked = available < 3*px(190) + 2*px(14);
        const int heightAvailable = frame.bottom - frame.top;
        const bool compact = stacked && heightAvailable < px(420);
        const int gap = px(compact ? 8 : 14);
        const int cardWidth = stacked ? std::min(available, px(490)) : (std::min(available, px(800)) - 2*gap)/3;
        const int width = stacked ? cardWidth : 3*cardWidth + 2*gap;
        const int headingSpace = px(compact ? 38 : 50);
        const int gapBelow = px(10), feedbackHeight = message ? px(40) : 0;
        const int statusSpace = message ? gapBelow + feedbackHeight : 0;
        const int reserved = px(64) + headingSpace + statusSpace + px(12);
        const int cardHeight = stacked ? std::clamp((heightAvailable-reserved-2*gap)/3, px(48), px(76)) : px(152);
        const int bodyHeight = stacked ? 3*cardHeight + 2*gap : cardHeight;
        const int height = headingSpace + bodyHeight + statusSpace;
        const int left = frame.left + (frame.right-frame.left-width)/2;
        const int top = frame.top + std::max(px(64), (heightAvailable-height)/2);
        heading = {left, top, left+width, top+px(34)};
        const RECT body{left, top+headingSpace, left+width, top+headingSpace+bodyHeight};
        for (size_t i=0; i<cards.size(); ++i) {
            int x = left + (stacked ? 0 : int(i)*(cardWidth+gap));
            int y = body.top + (stacked ? int(i)*(cardHeight+gap) : 0);
            cards[i] = {x, y, x+cardWidth, y+cardHeight};
        }
        feedback = {left, body.bottom+gapBelow, left+width, body.bottom+gapBelow+feedbackHeight};
    }

    // 操作期间仍显示入口页，反馈区只用于具体的结果与错误。
    void paint(HDC dc, const Fonts& f, std::wstring_view status, bool locking) const {
        draw(dc,locking ? L"正在锁定保险库" : L"开始使用",heading,f.title,ink);
        drawTextBlock(dc,status,feedback,f.caption,RGB(139,59,43),DT_WORDBREAK);
    }

    // 卡片整块都是原生按钮，键盘与鼠标走同一命令；按压和禁用状态对三个入口使用同一套配色。
    static void paintChoice(const DRAWITEMSTRUCT& item, const Fonts& f, const Choice& choice,
                            CardStyle style, COLORREF canvas) {
        const RECT r = item.rcItem;
        HDC dc = item.hDC;
        const auto px = [&](int n) { return f.px(n); };
        const bool disabled = item.itemState & ODS_DISABLED, pressed = item.itemState & ODS_SELECTED;
        fill(dc, r, canvas);
        roundBox(dc, r, px(22), disabled ? soft : pressed ? tint : white, pressed && !disabled ? green : border);
        const int mid = (r.top+r.bottom)/2;
        // 解锁页保留相同的三项操作；紧凑卡片省去说明，窄窗优先保证按钮名称完整可读。
        if (style == CardStyle::shortcut) {
            RECT label = r;
            if (r.right-r.left >= px(182)) {
                const int size = px(32);
                RECT symbol{r.left+px(14),mid-size/2,r.left+px(14)+size,mid-size/2+size};
                roundBox(dc,symbol,px(12),disabled ? soft : tint,disabled ? soft : tint);
                draw(dc,choice.icon,symbol,f.icons,disabled ? secondary : green,DT_CENTER);
                label.left = symbol.right+px(12);
                draw(dc,textOf(item.hwndItem),label,f.bodyBold,disabled ? secondary : ink);
            } else draw(dc,textOf(item.hwndItem),label,f.bodyBold,disabled ? secondary : ink,DT_CENTER);
            return;
        }
        const bool stacked = style == CardStyle::row;
        const int iconSize = px(40);
        const int iconY = stacked ? mid-iconSize/2 : r.top+px(18);
        RECT icon{r.left+px(18),iconY,r.left+px(18)+iconSize,iconY+iconSize};
        roundBox(dc,icon,px(14),disabled ? soft : tint,disabled ? soft : tint);
        draw(dc,choice.icon,icon,f.featureIcons,disabled ? secondary : green,DT_CENTER);
        const int textLeft = stacked ? icon.right+px(14) : icon.left;
        const int textRight = r.right-px(stacked ? 39 : 14);
        const int textTop = stacked ? mid-px(22) : icon.bottom+px(15);
        draw(dc,textOf(item.hwndItem),{textLeft,textTop,textRight,textTop+px(25)},f.section,disabled ? secondary : ink);
        draw(dc,choice.detail,{textLeft,textTop+px(26),textRight,textTop+px(47)},f.caption,secondary);
        const int arrowY = stacked ? mid : iconY+iconSize/2;
        draw(dc,L"\uE76C",{r.right-px(36),arrowY-px(12),r.right-px(14),arrowY+px(12)},
             f.captionSymbols,secondary,DT_CENTER);
    }
};
}
