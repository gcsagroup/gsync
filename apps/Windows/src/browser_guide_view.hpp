#pragma once
// 浏览器向导的原生对话框视图。只显示步骤、公开路径和操作，不接触配对密钥或修改浏览器配置。
#include "window_controls.hpp"
#include <array>

namespace pb::install_guide {
enum Action { closeGuide, openManager, directConnect, openBrowser, copyFolder, selectedFolder, back, renew };
struct GuideButton { Action action = closeGuide; std::wstring label{}; };
// actions[0] 是默认操作；次要操作只在相应步骤出现。
struct GuidePage {
    int step{};
    std::wstring heading, body, path;
    std::array<GuideButton, 3> actions{};
};

struct GuideView {
    enum Control { stepLabel = 510, headingLabel, bodyLabel, pathField, feedbackLabel, secondButton, thirdButton };
    static constexpr std::array<int, 3> buttons{IDOK, secondButton, thirdButton};
    HWND window{};
    ui::Fonts fonts;
    GuidePage page{};
    RECT header{}, footer{};
    HBRUSH pathBrush = CreateSolidBrush(ui::soft);
    ~GuideView() { DeleteObject(pathBrush); }

    // 原生静态文本保留读屏名称，只读输入框支持选中和复制完整的管理地址或扩展路径。
    void create(HWND dialog) {
        window = dialog;
        fonts.set(GetDpiForWindow(window));
        for (int id : {stepLabel, headingLabel, bodyLabel, feedbackLabel})
            ui::child(window, L"STATIC", L"", WS_CHILD | SS_OWNERDRAW, id, fonts.body);
        ui::child(window, L"EDIT", L"", WS_CHILD | WS_TABSTOP | ES_AUTOHSCROLL | ES_READONLY, pathField, fonts.input);
        for (int id : buttons)
            ui::child(window, L"BUTTON", L"", WS_CHILD | WS_TABSTOP | (id == IDOK ? BS_DEFPUSHBUTTON : BS_PUSHBUTTON),
                      id, fonts.body);
    }

    void position(RECT anchor, bool center) const {
        RECT bounds{0, 0, fonts.px(568), fonts.px(300)};
        AdjustWindowRectExForDpi(&bounds, GetWindowLongW(window, GWL_STYLE), FALSE,
                                 GetWindowLongW(window, GWL_EXSTYLE), fonts.dpi);
        MONITORINFO monitor{sizeof(MONITORINFO), {}, {}, 0};
        if (!GetMonitorInfoW(MonitorFromRect(&anchor, MONITOR_DEFAULTTONEAREST), &monitor)) return;
        const RECT work = monitor.rcWork;
        const int width = std::min(bounds.right - bounds.left, work.right - work.left);
        const int height = std::min(bounds.bottom - bounds.top, work.bottom - work.top);
        LONG x = anchor.left, y = anchor.top;
        if (center) { x += (anchor.right - anchor.left - width)/2; y += (anchor.bottom - anchor.top - height)/2; }
        SetWindowPos(window, nullptr, std::clamp<LONG>(x, work.left, work.right-width),
                     std::clamp<LONG>(y, work.top, work.bottom-height), width, height, SWP_NOACTIVATE | SWP_NOZORDER);
    }

    void layout() {
        RECT frame{};
        GetClientRect(window, &frame);
        const auto px = [&](int n) { return fonts.px(n); };
        const int left = px(24), right = frame.right-left;
        header = {0, 0, frame.right, px(82)};
        footer = {0, frame.bottom-px(62), frame.right, frame.bottom};
        const auto place = [&](int id, HFONT font, int x, int y, int w, int h) {
            auto child = GetDlgItem(window,id);
            SendMessageW(child, WM_SETFONT, reinterpret_cast<WPARAM>(font), FALSE);
            ui::place(child,x,y,w,h);
        };
        place(stepLabel,fonts.caption,left,px(10),right-left,px(24));
        place(headingLabel,fonts.title,left,px(34),right-left,px(38));
        const int bodyTop = header.bottom + px(16);
        const int feedbackY = footer.top - px(32);
        HDC dc = GetDC(window);
        // 地址紧跟实际说明文字；最长的加载提示仍为下方反馈与操作栏留出空间。
        const int textHeight = ui::measureText(dc,page.body,right-left,fonts.body).cy;
        const int pathY = std::min(feedbackY-px(34), bodyTop+textHeight+px(12));
        place(bodyLabel,fonts.body,left,bodyTop,right-left,(page.path.empty() ? feedbackY : pathY-px(6))-bodyTop);
        if (page.path.empty()) ShowWindow(GetDlgItem(window,pathField),SW_HIDE);
        else {
            place(pathField,fonts.input,left,pathY,right-left,px(27));
            SendDlgItemMessageW(window,pathField,EM_SETMARGINS,EC_LEFTMARGIN|EC_RIGHTMARGIN,MAKELPARAM(px(9),px(9)));
        }
        place(feedbackLabel,fonts.caption,left,feedbackY,right-left,px(28));
        int x = right;
        for (size_t i=0; i<buttons.size(); ++i) {
            const auto& label = page.actions[i].label;
            if (label.empty()) { ShowWindow(GetDlgItem(window,buttons[i]),SW_HIDE); continue; }
            HFONT font = i == 0 ? fonts.bodyBold : fonts.body;
            const int width = std::max<int>(px(76),ui::measureText(dc,label,0,font).cx+px(28));
            place(buttons[i],font,x-width,footer.top+px(13),width,px(36));
            x -= width+px(8);
        }
        ReleaseDC(window,dc);
        RedrawWindow(window,nullptr,nullptr,RDW_INVALIDATE | RDW_ALLCHILDREN);
    }

    void show(GuidePage next) {
        page = std::move(next);
        const auto step = L"步骤 " + std::to_wstring(page.step) + L" / 3";
        SetDlgItemTextW(window,stepLabel,step.c_str());
        SetDlgItemTextW(window,headingLabel,page.heading.c_str());
        SetDlgItemTextW(window,bodyLabel,page.body.c_str());
        SetDlgItemTextW(window,pathField,page.path.c_str());
        SetDlgItemTextW(window,feedbackLabel,L"");
        for (size_t i=0; i<buttons.size(); ++i) SetDlgItemTextW(window,buttons[i],page.actions[i].label.c_str());
        layout();
        // 自动回执可能在用户操作浏览器时到达，仅在本窗内修复已隐藏按钮的焦点。
        if (IsChild(window,GetFocus()) && !IsWindowVisible(GetFocus())) SetFocus(GetDlgItem(window,IDOK));
    }

    void paint() const {
        PAINTSTRUCT p{};
        const HDC dc = BeginPaint(window,&p);
        ui::fill(dc,p.rcPaint,ui::white);
        ui::fill(dc,header,ui::tint);
        ui::fill(dc,footer,ui::soft);
        ui::fill(dc,{0,footer.top,footer.right,footer.top+1},ui::border);
        EndPaint(window,&p);
    }

    // 系统负责焦点、默认按钮与无障碍；共享字体和圆角只作用于控件绘制。
    void drawLabel(const DRAWITEMSTRUCT& item) const {
        using namespace ui;
        const auto id = item.CtlID;
        const auto text = textOf(item.hwndItem);
        fill(item.hDC,item.rcItem,id == stepLabel || id == headingLabel ? tint : white);
        if (id == bodyLabel) drawTextBlock(item.hDC,text,item.rcItem,fonts.body,ink,DT_WORDBREAK);
        else draw(item.hDC,text,item.rcItem,id == headingLabel ? fonts.title : fonts.caption,
                  id == headingLabel ? ink : id == stepLabel ? greenDark : secondary);
    }

    void drawButton(const NMCUSTOMDRAW& item) const {
        using namespace ui;
        const bool primary = item.hdr.idFrom == IDOK, pressed = item.uItemState & CDIS_SELECTED;
        const auto face = primary ? (pressed ? greenDark : green) : pressed ? tint : white;
        fill(item.hdc,item.rc,soft);
        roundBox(item.hdc,item.rc,fonts.px(14),face,primary ? face : border);
        draw(item.hdc,textOf(item.hdr.hwndFrom),item.rc,primary ? fonts.bodyBold : fonts.body,primary ? white : ink,DT_CENTER);
    }
};
}
