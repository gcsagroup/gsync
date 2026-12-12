#pragma once
// 密码生成器不依赖保险库会话。独立入口仅生成与复制，编辑入口可将已确认的候选交给当前草稿。
#include "login_actions.hpp"
#include "private_clipboard.hpp"
#include "password_action_icon.hpp"

namespace pb::ui {
class PasswordGeneratorPanel {
public:
    enum { preview=800, refresh, copy, lengthLabel, lengthValue, slider, groupLabel, firstGroup, lastGroup=firstGroup+3, feedback };
    enum class Mode { standalone, editor };
    static constexpr int bodyHeight=164;
    explicit PasswordGeneratorPanel(Mode mode) : mode_(mode) {}
    bool standalone() const { return mode_==Mode::standalone; }
    PasswordGeneratorPanel(const PasswordGeneratorPanel&)=delete;
    ~PasswordGeneratorPanel() { clear(); }
    const std::wstring& value() const { return password_; }

    // 确认、取消与锁定共用清理路径，隐藏的子控件不能保留可读取的候选密码。
    void discard(HWND window) {
        clear();
        SetDlgItemTextW(window,preview,L"");
    }

    // 原生滑块和复选按钮保留键盘与读屏语义，图标的操作名称由原生按钮提供。
    void create(HWND window,const Fonts& f) {
        constexpr DWORD tab=WS_CHILD|WS_TABSTOP;
        for (auto [id,label] : {std::pair{preview,L""},{lengthLabel,L"长度"},{lengthValue,L""},{groupLabel,L"字符"},{feedback,L""}})
            child(window,L"STATIC",label,WS_CHILD|SS_OWNERDRAW,id,f.body);
        child(window,L"BUTTON",L"重新生成",tab|BS_OWNERDRAW,refresh,f.icons);
        if (!standalone()) child(window,L"BUTTON",L"复制密码",tab|BS_OWNERDRAW,copy,f.icons);
        auto track=child(window,TRACKBAR_CLASSW,L"密码长度",tab|TBS_NOTICKS,slider,f.body);
        send(track,TBM_SETRANGE,FALSE,MAKELONG(minLoginLength,maxLoginLength));
        send(track,TBM_SETPOS,TRUE,defaultLoginLength);
        constexpr std::array names{L"小写字母",L"大写字母",L"数字",L"符号"};
        for (int i=0;i<4;++i) {
            auto check=child(window,L"BUTTON",names[i],tab|BS_AUTOCHECKBOX|BS_PUSHLIKE,firstGroup+i,f.body);
            send(check,BM_SETCHECK,BST_CHECKED);
        }
        regenerate(window);
    }

    // 刷新、复制紧贴候选密码。下方两行共用标签列，压缩工作区时仍给底部动作留出空间。
    void layout(HWND window,const Fonts& f,int right,int top,int footer) {
        const int height=std::clamp(footer-12-top,0,bodyHeight);
        auto y=[&](int n){return f.px(top)+MulDiv(f.px(height),n,bodyHeight);};
        auto at=[&](int id,int l,int t,int r,int b){
            place(GetDlgItem(window,id),f.px(l),y(t),f.px(r)-f.px(l),y(b)-y(t));
        };
        sample_={f.px(24),y(0),f.px(right),y(74)};
        const int tools=right-(standalone() ? 48 : 84);
        at(preview,38,3,tools,71);
        at(refresh,tools,19,tools+34,55);
        if (!standalone()) at(copy,tools+36,19,tools+70,55);
        at(lengthLabel,24,94,80,126);
        at(slider,84,96,right-54,124);
        at(lengthValue,right-50,94,right,126);
        at(groupLabel,24,134,80,164);
        for (int i=0;i<4;++i) at(firstGroup+i,84+i*(right-84)/4,134,84+(i+1)*(right-84)/4-3,164);
        place(GetDlgItem(window,feedback),f.px(24),f.px(footer+15),f.px(right-148),f.px(34));
    }

    void paintSample(HDC dc,const Fonts& f) const {
        roundBox(dc,sample_,f.px(20),tint,tint);
    }

    // 系统拖动与方向键都会发滚动通知；只在长度实际变化时重抽一次。
    void scroll(HWND window) {
        const int next=static_cast<int>(send(GetDlgItem(window,slider),TBM_GETPOS));
        if (next!=length_) {
            length_=next;
            // 原生滑块只使旧滑柄矩形失效，自绘圆点比它宽；拖动或按键时须更新整条细轨。
            InvalidateRect(GetDlgItem(window,slider),nullptr,FALSE);
            regenerate(window);
        }
    }

    bool click(HWND window,int id) {
        if (id==refresh) regenerate(window);
        else if ((id==copy || (id==IDOK && standalone())) && !password_.empty()) {
            copied_=copyPrivateText(window,password_);
            SetDlgItemTextW(window,feedback,copied_ ? L"" : L"复制失败，请重试");
            if (standalone()) SetDlgItemTextW(window,IDOK,copied_ ? L"已复制" : L"重试复制");
            else InvalidateRect(GetDlgItem(window,copy),nullptr,FALSE);
        } else if (id>=firstGroup && id<=lastGroup) {
            const unsigned bit=1u<<(id-firstGroup);
            const bool checked=send(GetDlgItem(window,id),BM_GETCHECK)==BST_CHECKED;
            if (!checked && groups_==bit) {
                send(GetDlgItem(window,id),BM_SETCHECK,BST_CHECKED);
            } else {
                groups_=checked ? groups_|bit : groups_&~bit;
                regenerate(window);
            }
        } else return false;
        return true;
    }

    bool drawItem(const DRAWITEMSTRUCT& item,const Fonts& f) const {
        const int id=item.CtlID;
        if ((id<preview || id>groupLabel || id==slider) && id!=feedback) return false;
        ControlPaintBuffer buffer(item.hDC,item.rcItem);
        const auto dc=buffer.dc();
        RECT r=item.rcItem;
        const bool action=id==refresh || id==copy;
        fill(dc,r,id==preview || action ? tint : paper);
        if (id==preview) {
            if (password_.empty()) draw(dc,L"生成失败，请重试",r,f.body,secondary,DT_CENTER);
            else paintPassword(dc,r,f);
        } else if (action) {
            const bool pressed=item.itemState & ODS_SELECTED;
            if (pressed) roundBox(dc,r,f.px(12),white,white);
            const auto icon=id==refresh ? PasswordIcon::refresh : copied_ ? PasswordIcon::done : PasswordIcon::copy;
            drawPasswordIcon(dc,r,f,icon,item.itemState&ODS_DISABLED ? secondary : greenDark);
        } else if (id==lengthValue) {
            draw(dc,textOf(item.hwndItem),r,f.bodyBold,greenDark,DT_RIGHT);
        } else draw(dc,textOf(item.hwndItem),r,f.small,secondary);
        return true;
    }

    // 在一个缓冲区中覆盖底色、轨道和圆点。整帧接管绘制，拖动期间不会夹入系统滑柄。
    // 位置与命中范围仍取自 TRACKBAR，鼠标捕获、读屏和方向键均沿用原生行为。
    LRESULT customDraw(const NMCUSTOMDRAW& item,const Fonts& f) const {
        const int id=static_cast<int>(item.hdr.idFrom);
        RECT r=item.rc;
        if (id==slider) {
            if (item.dwDrawStage!=CDDS_PREPAINT) return CDRF_DODEFAULT;
            RECT thumb{},rail{};
            GetClientRect(item.hdr.hwndFrom,&r);
            send(item.hdr.hwndFrom,TBM_GETCHANNELRECT,0,reinterpret_cast<LPARAM>(&rail));
            send(item.hdr.hwndFrom,TBM_GETTHUMBRECT,0,reinterpret_cast<LPARAM>(&thumb));
            ControlPaintBuffer buffer(item.hdc,r);
            const auto dc=buffer.dc();
            fill(dc,r,paper);
            const int x=(thumb.left+thumb.right)/2,y=(thumb.top+thumb.bottom)/2,radius=f.px(7);
            rail.top=y-f.px(2); rail.bottom=y+f.px(2);
            roundBox(dc,rail,rail.bottom-rail.top,border,border);
            rail.right=std::clamp<LONG>(x,rail.left,rail.right);
            if (!IsRectEmpty(&rail)) roundBox(dc,rail,rail.bottom-rail.top,green,green);
            roundBox(dc,{x-radius,y-radius,x+radius,y+radius},2*radius,green,green);
            return CDRF_SKIPDEFAULT;
        }
        if (id<firstGroup || id>lastGroup || item.dwDrawStage!=CDDS_PREPAINT) return CDRF_DODEFAULT;
        const bool on=send(item.hdr.hwndFrom,BM_GETCHECK)==BST_CHECKED;
        constexpr std::array labels{L"a–z",L"A–Z",L"0–9",L"@#%"};
        fill(item.hdc,r,paper);
        roundBox(item.hdc,r,f.px(10),on ? tint : soft,on ? tint : soft);
        draw(item.hdc,labels[id-firstGroup],r,f.bodyBold,on ? greenDark : secondary,DT_CENTER);
        return CDRF_SKIPDEFAULT;
    }
private:
    const Mode mode_;
    RECT sample_{};
    unsigned groups_=allLoginGroups;
    int length_=defaultLoginLength;
    bool copied_{};
    std::wstring password_;

    void clear() {
        SecureZeroMemory(password_.data(),password_.size()*sizeof(wchar_t));
        password_.clear();
    }
    // 随机源失败时清空旧结果并禁止确认，避免把上一组预览误当作新设置的结果。
    void regenerate(HWND window) {
        clear();
        copied_=false;
        try {
            password_=generateLoginPassword(length_,groups_);
            SetDlgItemTextW(window,preview,password_.c_str());
        } catch (const Fault&) {
            SetDlgItemTextW(window,preview,L"生成失败，请重试");
        }
        SetDlgItemTextW(window,lengthValue,(std::to_wstring(length_)+L" 位").c_str());
        SetDlgItemTextW(window,feedback,L"");
        if (standalone()) SetDlgItemTextW(window,IDOK,L"复制密码");
        EnableWindow(GetDlgItem(window,IDOK),!password_.empty());
        if (!standalone()) {
            EnableWindow(GetDlgItem(window,copy),!password_.empty());
            InvalidateRect(GetDlgItem(window,copy),nullptr,FALSE);
        }
    }
    // 长密码按实测字宽分行居中；不插入空格，不省略字符，显示与复制使用同一份预览。
    void paintPassword(HDC dc,RECT r,const Fonts& f) const {
        const auto old=SelectObject(dc,f.section);
        const int width=std::max<LONG>(1,r.right-r.left);
        std::vector<std::wstring_view> lines;
        std::wstring_view rest(password_);
        while (!rest.empty()) {
            int fit=0; SIZE extent{};
            GetTextExtentExPointW(dc,rest.data(),static_cast<int>(rest.size()),width,&fit,nullptr,&extent);
            const auto count=std::max(1,fit);
            lines.push_back(rest.substr(0,count));
            rest.remove_prefix(count);
        }
        TEXTMETRICW tm{};
        GetTextMetricsW(dc,&tm);
        const int h=tm.tmHeight;
        int y=(r.top+r.bottom-static_cast<int>(lines.size())*h)/2;
        SetBkMode(dc,TRANSPARENT);
        SetTextColor(dc,ink);
        for (auto line : lines) {
            RECT row{r.left,y,r.right,y+h};
            DrawTextW(dc,line.data(),static_cast<int>(line.size()),&row,DT_LEFT|DT_SINGLELINE|DT_NOPREFIX);
            y+=h;
        }
        SelectObject(dc,old);
    }
};
}
