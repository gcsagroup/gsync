#pragma once
// 未解锁首屏拥有独立于资料库侧栏的布局。首次进入优先打开文件；有最近位置时优先解锁。
#include "window_controls.hpp"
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
    static constexpr COLORREF canvas = RGB(244,247,246);
    static constexpr int brandSize = 48;
    RECT panel{}, brand{}, heading{}, locationLabel{}, location{}, browse{}, password{}, eye{}, primary{}, hello{}, feedback{}, progress{};
    std::array<RECT,2> alternatives{};
    bool recent{};

    // 主卡承载当前任务；次级入口放在卡外。等待时保留提交前的卡片高度。
    void arrange(RECT frame, const ui::Fonts& fonts, bool known, bool biometric, bool message) {
        recent=known;
        auto px=[&](int n){return fonts.px(n);};
        int width=std::min<int>(px(464),frame.right-px(32));
        int left=(frame.right-width)/2, right=left+width, inner=left+px(24), end=right-px(24);
        int height=28+brandSize+8+28+20+(known ? 74 : 0)+44+24+(biometric ? 40 : 0)+(message ? 42 : 0);
        int top=std::max<int>(px(34),(frame.bottom-px(height+46))/2);
        panel={left,top,right,top+px(height)};
        // 图标、品牌名沿卡片中轴上下排列，表单仍共用左右内边距。
        int mid=(inner+end)/2;
        int iconSize=px(brandSize), iconLeft=mid-iconSize/2, iconTop=top+px(28);
        brand={iconLeft,iconTop,iconLeft+iconSize,iconTop+iconSize};
        heading={inner,brand.bottom+px(8),end,brand.bottom+px(36)};
        int y=heading.bottom+px(20);
        progress={inner,y,end,panel.bottom-px(18)};
        // 标签独占一行；路径文字与完整的文件选择按钮共享上下边界，各档缩放使用同一条中心线。
        locationLabel={inner,y,end,y+px(18)};
        browse={end-px(44),locationLabel.bottom,end,locationLabel.bottom+px(44)};
        location={inner,browse.top,browse.left-px(8),browse.bottom};
        if (known) y=browse.bottom+px(12);
        primary={known ? end-px(82) : inner,y,end,y+px(44)};
        password={inner,y,primary.left-px(8),primary.bottom};
        eye={password.right-px(44),y+px(5),password.right-px(6),primary.bottom-px(5)};
        y=primary.bottom;
        hello={inner,y+px(4),end,y+px(40)};
        if (biometric) y=hello.bottom;
        feedback={inner,y+px(6),end,y+px(42)};
        int footer=panel.bottom+px(6);
        alternatives={RECT{mid-px(112),footer,mid-px(5),footer+px(40)},
                      RECT{mid+px(5),footer,mid+px(112),footer+px(40)}};
    }

    void paint(HDC dc, const ui::Fonts& fonts, HICON icon, std::wstring_view path, std::wstring_view status,
               bool locking, bool waiting, bool focused) const {
        using namespace ui;
        auto px=[&](int n){return fonts.px(n);};
        RECT shadow=panel; OffsetRect(&shadow,0,px(2));
        roundBox(dc,shadow,px(30),RGB(224,231,227),RGB(224,231,227));
        roundBox(dc,panel,px(30),white,border);
        DrawIconEx(dc,brand.left,brand.top,icon,brand.right-brand.left,brand.bottom-brand.top,0,nullptr,DI_NORMAL);
        draw(dc,locking?L"正在锁定保险库":L"PB Sync",heading,fonts.brand,ink,DT_CENTER);
        if(waiting) return;
        if(recent) {
            draw(dc,L"数据库路径",locationLabel,fonts.caption,secondary);
            draw(dc,compactLocation(dc,path,location.right-location.left,fonts.small),location,fonts.small,ink);
            fill(dc,{location.left,location.bottom,browse.right,location.bottom+px(1)},border);
            if(!locking) {
                roundBox(dc,password,px(18),white,focused ? green : RGB(164,183,176));
                draw(dc,L"\uE72E",{password.left+px(4),password.top,password.left+px(35),password.bottom},fonts.icons,green,DT_CENTER);
            }
        }
        drawTextBlock(dc,status,feedback,fonts.caption,RGB(139,59,43),DT_WORDBREAK|DT_END_ELLIPSIS);
    }

    // 进度与文案同行，首次创建和最近解锁都能在原表单区域内完整显示。
    static void paintProgress(HDC dc, RECT area, const ui::Fonts& fonts, std::wstring_view label, float angle) {
        using namespace ui;
        fill(dc,area,white);
        int size=fonts.px(18), gap=fonts.px(10), width=measureText(dc,label,0,fonts.body).cx;
        int x=(area.left+area.right-size-gap-width)/2, y=(area.top+area.bottom-size)/2;
        {
            Gdiplus::Graphics graphics(dc); shapes::configure(graphics);
            Gdiplus::Pen pen(shapes::color(green),float(fonts.px(2)));
            graphics.DrawArc(&pen,x,y,size,size,angle,260.f);
        }
        draw(dc,label,{x+size+gap,area.top,area.right,area.bottom},fonts.body,ink);
    }

};
}
