#pragma once
// 未解锁首屏拥有独立于资料库侧栏的布局。首次进入优先打开文件；有最近位置时优先解锁。
#include "window_text.hpp"
#include <array>

namespace pb {
// 只压缩展示文本。优先保留文件名，文件名自身过长时保留结尾和扩展名。
inline std::wstring compactLocation(HDC dc, std::wstring_view path, int width, HFONT font) {
    auto fits = [&](std::wstring_view text) { return ui::measureText(dc,text,0,font).cx <= width; };
    if (path.empty() || width <= 0) return {};
    if (fits(path)) return std::wstring(path);
    if (!fits(L"…")) return {};
    const auto slash = path.find_last_of(L"/\\");
    const size_t tail = slash == path.npos ? 0 : path.size()-slash;
    auto display = [&](size_t keep) {
        const size_t prefix = std::min<size_t>(3, keep/2);
        const size_t end = std::min(keep-prefix, std::max(tail, (keep+1)/2));
        size_t left = keep-end, right = path.size()-end;
        if (left && IS_HIGH_SURROGATE(path[left-1])) --left;
        if (right < path.size() && IS_LOW_SURROGATE(path[right])) ++right;
        return std::wstring(path.substr(0,left)) + L"…" + std::wstring(path.substr(right));
    };
    size_t lo=0, hi=path.size()-1;
    while (lo<hi) {
        const auto mid=lo+(hi-lo+1)/2;
        if (fits(display(mid))) lo=mid; else hi=mid-1;
    }
    return display(lo);
}

struct VaultLanding {
    RECT panel{}, banner{}, brand{}, heading{}, location{}, password{}, primary{}, hello{}, feedback{};
    RECT progress{};
    std::array<RECT,3> alternatives{};
    bool recent{};

    // 窗口以 DIP 排版；隐藏的状态行不占空间。两个或三个次级入口平分同一行。
    void arrange(RECT frame,const ui::Fonts& fonts,bool known,bool biometric,bool message) {
        recent=known;
        auto px=[&](int n){return fonts.px(n);};
        const int width=std::min<int>(px(464),frame.right-px(40));
        const int left=(frame.right-width)/2, right=left+width;
        const int inset=px(28), inner=left+inset, end=right-inset;
        int height=112+20+44+14+44+24;
        if(known) height+=48+42+12;
        if(biometric) height+=42;
        if(message) height+=42;
        const int top=std::max<int>(px(34),(frame.bottom-px(height))/2);
        panel={left,top,right,top+px(height)};
        banner={left,top,right,top+px(112)};
        progress={inner,banner.bottom+px(10),end,panel.bottom-px(10)};
        brand={inner,top+px(16),end,top+px(48)};
        heading={inner,top+px(54),end,top+px(96)};
        int y=banner.bottom+px(20);
        location={inner,y,end,y+px(48)};
        if(known) y=location.bottom;
        password={inner,y,end,y+px(42)};
        if(known) y=password.bottom+px(12);
        primary={inner,y,end,y+px(44)}; y=primary.bottom;
        hello={inner,y+px(4),end,y+px(42)};
        if(biometric) y=hello.bottom;
        feedback={inner,y+px(4),end,y+px(42)};
        if(message) y=feedback.bottom;
        y+=px(14);
        const int count=known?3:2, gap=px(8), room=end-inner-gap*(count-1);
        for(int i=0;i<count;++i)
            alternatives[i]={inner+i*room/count+i*gap,y,inner+(i+1)*room/count+i*gap,y+px(44)};
    }

    // 品牌区的三条细弧在边界内裁切，与 Apple、Android 入口使用相同位置和色阶。
    void paint(HDC dc,const ui::Fonts& fonts,HICON icon,std::wstring_view path,std::wstring_view status,bool locking,bool waiting,bool chosen) const {
        using namespace ui;
        auto px=[&](int n){return fonts.px(n);};
        RECT shadow=panel; OffsetRect(&shadow,0,px(3));
        roundBox(dc,shadow,px(34),RGB(206,221,214),RGB(206,221,214));
        roundBox(dc,panel,px(34),RGB(255,255,255),RGB(212,225,218));
        const int saved=SaveDC(dc);
        IntersectClipRect(dc,banner.left,banner.top,banner.right,banner.bottom);
        roundBox(dc,panel,px(34),RGB(20,67,58),RGB(20,67,58));
        {
            Gdiplus::Graphics g(dc); shapes::configure(g);
            Gdiplus::Pen pen(shapes::color(RGB(48,99,86)),static_cast<float>(px(1)));
            for(int n:{84,116,148}) {
                const int r=px(n);
                g.DrawEllipse(&pen,static_cast<int>(banner.right)-px(8)-r,static_cast<int>(banner.bottom)+px(38)-r,2*r,2*r);
            }
        }
        RestoreDC(dc,saved);
        DrawIconEx(dc,brand.left,brand.top,icon,px(32),px(32),0,nullptr,DI_NORMAL);
        RECT wordmark=brand; wordmark.left+=px(42);
        draw(dc,L"PBsync",wordmark,fonts.bodyBold,RGB(224,241,230));
        draw(dc,locking?L"正在锁定保险库":recent?L"解锁保险库":L"我的保险库",heading,fonts.title,RGB(255,255,255));
        if(waiting) return;
        if(recent) {
            RECT label=location; label.bottom=label.top+px(18);
            draw(dc,chosen?L"所选位置":L"最近打开",label,fonts.caption,RGB(78,105,94));
            RECT value=location; value.top=label.bottom+px(2);
            const auto display = compactLocation(dc, path, value.right-value.left, fonts.small);
            drawTextBlock(dc,display,value,fonts.small,RGB(32,53,45),DT_SINGLELINE);
            if(!locking) roundBox(dc,password,px(16),RGB(255,255,255),RGB(156,180,167));
        }
        drawTextBlock(dc,status,feedback,fonts.caption,RGB(139,59,43),DT_WORDBREAK|DT_END_ELLIPSIS);
    }
    // 等待控件覆盖原表单区域。动画只重绘这一子窗口，不改变卡片和标题的位置。
    static void paintProgress(HDC dc, RECT area, const ui::Fonts& fonts, std::wstring_view label, float angle) {
        using namespace ui;
        auto px = [&](int n) { return fonts.px(n); };
        fill(dc, area, RGB(255,255,255));
        const int center = (area.left + area.right) / 2;
        const int top = (area.top + area.bottom - px(88)) / 2;
        RECT badge{center-px(26), top, center+px(26), top+px(52)};
        roundBox(dc, badge, px(52), RGB(232,244,237), RGB(232,244,237));
        {
            Gdiplus::Graphics graphics(dc);
            shapes::configure(graphics);
            const float stroke = static_cast<float>(px(3));
            Gdiplus::Pen track(shapes::color(RGB(184,213,199)),stroke);
            Gdiplus::Pen arc(shapes::color(RGB(0,107,89)),stroke);
            arc.SetLineCap(Gdiplus::LineCapRound,Gdiplus::LineCapRound,Gdiplus::DashCapRound);
            Gdiplus::RectF circle(static_cast<float>(center-px(12)),static_cast<float>(top+px(14)),
                                 static_cast<float>(px(24)),static_cast<float>(px(24)));
            graphics.DrawEllipse(&track,circle);
            graphics.DrawArc(&arc,circle,angle,112.0f);
        }
        draw(dc,label,{area.left,top+px(64),area.right,top+px(88)},fonts.bodyBold,RGB(36,66,55),DT_CENTER);
    }

};
}
