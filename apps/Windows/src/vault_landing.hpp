#pragma once
// 未解锁首屏拥有独立于资料库侧栏的布局。首次进入优先打开文件；有最近位置时优先解锁。
#include "window_text.hpp"
#include <array>

namespace pb {
struct VaultLanding {
    RECT panel{}, banner{}, brand{}, heading{}, location{}, password{}, primary{}, hello{}, feedback{};
    std::array<RECT,3> alternatives{};
    bool recent{};

    // 窗口以 DIP 排版；隐藏的状态行不占空间。两个或三个次级入口平分同一行。
    void arrange(RECT frame,const ui::Fonts& fonts,bool known,bool biometric,bool message) {
        recent=known;
        auto px=[&](int n){return fonts.px(n);};
        const int width=std::min<int>(px(464),frame.right-px(40));
        const int left=(frame.right-width)/2, right=left+width;
        const int inset=px(28), inner=left+inset, end=right-inset;
        int height=136+24+48+14+44+24;
        if(known) height+=18+42+42+12;
        if(biometric) height+=42;
        if(message) height+=42;
        const int top=std::max<int>(px(34),(frame.bottom-px(height))/2);
        panel={left,top,right,top+px(height)};
        banner={left,top,right,top+px(136)};
        brand={inner,top+px(22),end,top+px(54)};
        heading={inner,top+px(68),end,top+px(114)};
        int y=banner.bottom+px(24);
        location={inner,y,end,y+px(60)};
        if(known) y=location.bottom;
        password={inner,y,end,y+px(42)};
        if(known) y=password.bottom+px(12);
        primary={inner,y,end,y+px(48)}; y=primary.bottom;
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
    void paint(HDC dc,const ui::Fonts& fonts,HICON icon,std::wstring_view path,std::wstring_view status,bool locking) const {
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
        if(recent) {
            RECT label=location; label.bottom=label.top+px(18);
            draw(dc,L"最近打开",label,fonts.caption,RGB(78,105,94));
            RECT value=location; value.top=label.bottom+px(2);
            drawTextBlock(dc,path,value,fonts.small,RGB(32,53,45),DT_WORDBREAK|DT_END_ELLIPSIS);
            if(!locking) roundBox(dc,password,px(16),RGB(255,255,255),RGB(156,180,167));
        }
        drawTextBlock(dc,status,feedback,fonts.caption,RGB(69,89,81),DT_WORDBREAK|DT_END_ELLIPSIS);
    }
};
}
