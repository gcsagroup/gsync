#pragma once
// 已选文件或有最近位置时的解锁表单。未选定保险库的三个入口由 VaultStartView 布局。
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
    static constexpr auto changeFileLabel = L"更换文件";
    static constexpr int maxWidth=800, pageMargin=24, titleSpace=50, cardPadding=24, inputHeight=44;
    static int contentWidth(int width, const ui::Fonts& f, int gap) {
        // 三个等宽入口需要整像素，跨页面沿用同一个取整后的左右边缘。
        return (std::min(width-2*f.px(pageMargin),f.px(maxWidth))-2*gap)/3*3+2*gap;
    }
    RECT heading{}, panel{}, icon{}, name{}, location{}, divider{}, credentialLabel{};
    RECT password{}, eye{}, primary{}, hello{}, openFile{};
    std::array<RECT,2> alternatives{};

    // 路径与更换入口同行；优先保留完整操作，再压缩路径中段。
    void arrange(RECT frame, const ui::Fonts& f, bool showHello, int pathWidth) {
        const auto px = [&](int n) { return f.px(n); };
        const int frameWidth = frame.right-frame.left, frameHeight = frame.bottom-frame.top;
        const bool compact = frameHeight < px(420);
        const int gap = px(compact ? 8 : 14), pad = px(compact ? 14 : cardPadding);
        const int width = contentWidth(frameWidth,f,gap), optionWidth = (width-gap)/2;
        const int left = frame.left+(frameWidth-width)/2, right = left+width;
        const int inner = left+pad, end = right-pad;
        const int headingSpace = px(compact ? 38 : titleSpace), identityHeight = px(compact ? 46 : 48);
        const int sectionGap = px(compact ? 8 : 16), labelHeight = px(36);
        const int fieldHeight = px(compact ? 40 : inputHeight), optionHeight = px(compact ? 42 : 60);
        // 输入框上方的标签行兼作错误提示，卡片底部只留内边距。
        const int panelHeight = 2*pad+identityHeight+sectionGap+1+labelHeight+2*px(4)+fieldHeight;
        const int groupHeight = headingSpace+panelHeight+gap+optionHeight;
        const int top = frame.top+std::max(px(64), (frameHeight-groupHeight)/2);
        heading = {left,top,right,top+px(34)};
        panel = {left,top+headingSpace,right,top+headingSpace+panelHeight};
        icon = {inner,panel.top+pad,inner+identityHeight,panel.top+pad+identityHeight};
        name = {icon.right+px(14),icon.top,end,icon.bottom-px(24)};
        const int openWidth=px(96), textGap=px(8);
        const int textEnd=std::min<LONG>(name.left+pathWidth,end-openWidth-textGap);
        location = {name.left,name.bottom,textEnd,icon.bottom};
        openFile = {textEnd+textGap,location.top,textEnd+textGap+openWidth,location.bottom};
        divider = {inner,icon.bottom+sectionGap,end,icon.bottom+sectionGap+1};
        hello = {end-px(158),divider.bottom+px(4),end,divider.bottom+px(4)+labelHeight};
        credentialLabel = {inner,hello.top,showHello ? hello.left-px(8) : end,hello.bottom};
        const int fieldTop = hello.bottom+px(4);
        primary = {end-px(92),fieldTop,end,fieldTop+fieldHeight};
        password = {inner,fieldTop,primary.left-px(10),primary.bottom};
        eye = {password.right-px(44),fieldTop+px(4),password.right-px(5),password.bottom-px(4)};
        for (size_t i=0; i<alternatives.size(); ++i) {
            const int x = left+int(i)*(optionWidth+gap), y = panel.bottom+gap;
            alternatives[i] = {x,y,i==0 ? x+optionWidth : right,y+optionHeight};
        }
    }

    // 本地标题只截取文件名；远端地址作为完整位置单独展示，不将 URL 当作 Windows 路径解析。
    static std::wstring_view vaultName(std::wstring_view path, bool remote) {
        if (remote) return L"WebDAV 保险库";
        const auto split = path.find_last_of(L"/\\");
        const auto filename=split==path.npos ? path : path.substr(split+1);
        const auto dot=filename.find_last_of(L'.');
        return dot==0 ? filename : filename.substr(0,dot);
    }

    // 提交后保留库名、位置及凭据框，只有发起操作的按钮显示忙碌状态。
    void paint(HDC dc, const ui::Fonts& fonts, std::wstring_view path, bool remote, std::wstring_view status,
               bool locking) const {
        using namespace ui;
        auto px=[&](int n){return fonts.px(n);};
        draw(dc,locking ? L"正在锁定保险库" : L"解锁保险库",heading,fonts.title,ink);
        roundBox(dc,panel,px(22),white,border);
        roundBox(dc,icon,px(14),tint,tint);
        draw(dc,remote ? L"\uE774" : L"\uE8A5",icon,fonts.featureIcons,green,DT_CENTER);
        draw(dc,vaultName(path,remote),name,fonts.section,ink);
        draw(dc,compactLocation(dc,path,location.right-location.left,fonts.small),location,fonts.small,secondary);
        fill(dc,divider,border);
        if (locking) return;
        if (status.empty()) draw(dc,L"解锁凭据",credentialLabel,fonts.bodyBold,ink);
        else drawTextBlock(dc,status,credentialLabel,fonts.caption,RGB(139,59,43),DT_WORDBREAK|DT_VCENTER);
        roundBox(dc,password,px(16),white,RGB(164,183,176));
    }

    // 没有可见文案时圆弧单独居中。系统关闭动画时在相同位置显示静态圆弧。
    static void paintBusyButton(HDC dc, RECT area, const ui::Fonts& fonts, std::wstring_view visibleLabel, float angle,
                                bool primary, COLORREF backdrop) {
        using namespace ui;
        fill(dc,area,backdrop);
        roundBox(dc,area,fonts.px(primary ? 15 : 22),primary ? green : white,primary ? green : border);
        const auto tone = primary ? white : green;
        const int size=fonts.px(visibleLabel.empty() ? 18 : 14), gap=fonts.px(6);
        const int labelSpace=visibleLabel.empty() ? 0 : gap+measureText(dc,visibleLabel,0,fonts.bodyBold).cx;
        const int x=(area.left+area.right-size-labelSpace)/2, y=(area.top+area.bottom-size)/2;
        {
            Gdiplus::Graphics graphics(dc); shapes::configure(graphics);
            Gdiplus::Pen pen(shapes::color(tone),float(fonts.px(2)));
            graphics.DrawArc(&pen,x,y,size,size,angle,260.f);
        }
        if (!visibleLabel.empty())
            draw(dc,visibleLabel,{x+size+gap,area.top,area.right,area.bottom},fonts.bodyBold,tone);
    }

};
}
