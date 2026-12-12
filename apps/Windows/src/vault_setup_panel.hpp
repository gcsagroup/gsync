#pragma once
// 新建本地库和连接 WebDAV 的表单外观与字段交互。页面导航、提交和保险库读写由宿主管理。
#include "vault_landing.hpp"

namespace pb::ui {
// 每个步骤只布局实际可操作的字段，服务器认证与保险库凭据各自校验。
enum class SetupStep { local, server, remoteCreate, unlock };
class VaultSetupPanel {
public:
    explicit VaultSetupPanel(SetupStep initial) : step(initial) {}
    SetupStep step;
    bool local() const { return step==SetupStep::local; }
    bool creating() const { return local() || step==SetupStep::remoteCreate; }
    bool serverFields() const { return step==SetupStep::server; }
    int firstField() const { return step==SetupStep::remoteCreate ? 4 : step==SetupStep::unlock ? 3 : 0; }
    int fieldEnd() const { return step==SetupStep::remoteCreate ? 6 : step==SetupStep::unlock ? 4 : 3; }
    int width() const { return VaultLanding::maxWidth; }
    // 两个页面的原生字段同属主窗，以独立 ID 保留各自的 Tab 顺序和通知路由。
    static constexpr int remoteOffset=1000;
    int controlId(int role) const { return local() ? role : remoteOffset+role; }
    HWND widget(HWND window,int role) const { return GetDlgItem(window,controlId(role)); }
    int height() const { return creating() ? 362 : serverFields() ? 336 : 258; }
    bool isFile(size_t index) const { return local() && index == 0; }
    static constexpr int firstEye = 600, feedbackId = 719;
    static constexpr int createSubmit = 720, createBack = 721;
    int errorField = -1;
    struct Row { RECT label{}, box{}, hint{}; };
    std::array<Row, 6> fields{};
    static constexpr int remoteTarget=706;
    RECT card{}, divider{}, heading{}, cancel{}, submit{}, feedback{};

    // 与解锁页共用主栏宽度和品牌区留白。窄窗新建表单额外预留一行确认密码。
    RECT bounds(RECT frame,const Fonts& f) const {
        const int width=VaultLanding::contentWidth(frame.right,f,f.px(frame.bottom<f.px(420) ? 8 : 14));
        const int desired=height()+(creating() && width<f.px(540) ? extraPasswordRow : 0);
        const int h=std::min<int>(f.px(desired),std::max<int>(0,frame.bottom-f.px(64)));
        const int x=(frame.right-width)/2, y=std::max(f.px(64),(int(frame.bottom)-h)/2);
        return {x,y,x+width,y+h};
    }

    // 地址独占一行，服务器账号和密码并排。进入保险库步骤后使用独立的密码字段。
    void arrange(RECT client, const Fonts& f) {
        auto px = [&](int n) { return f.px(n); };
        if (creating()) { arrangeCreate(client,f); return; }
        const bool compact = client.bottom-client.top < px(height()-8);
        const int pad = px(compact ? 10 : VaultLanding::cardPadding);
        const int gap = px(compact ? 4 : 10), right = client.right;
        const int leftMargin = client.left;
        const int top = client.top;
        heading = {leftMargin,top,right,top+px(compact ? 28 : 34)};
        card = {leftMargin,top+px(compact ? 34 : VaultLanding::titleSpace),right,client.bottom};
        const int buttonHeight = px(compact ? 32 : VaultLanding::inputHeight);
        const int bottom=card.bottom-pad;
        submit = {right-pad-px(106),bottom-buttonHeight,right-pad,bottom};
        cancel = {submit.left-px(92),submit.top,submit.left-px(8),submit.bottom};
        const int left=card.left+pad, end=card.right-pad, mid=(left+end)/2;
        feedback={left,submit.top-px(32),end,submit.top-px(2)};
        const int rowSpace=(feedback.top-card.top-pad)/(serverFields() ? 2 : 1);
        for (int i=firstField(); i<fieldEnd(); ++i) {
            const int row=(i==1 || i==2) ? 1 : 0;
            int x=left, edge=end;
            if (i==1) edge=mid-px(7);
            if (i==2) x=mid+px(7);
            const int y = card.top+pad+row*rowSpace;
            const int boxHeight = std::min(px(VaultLanding::inputHeight), std::max(f.inputLineHeight+px(3),rowSpace-gap-px(compact ? 20 : 24)));
            const int labelBottom = y+rowSpace-gap-boxHeight-px(2);
            fields[i] = {{x,y,edge,labelBottom},{x,labelBottom+px(2),edge,y+rowSpace-gap}};
        }
    }

    // 显隐只切换原生 EDIT 的遮罩，不复制密码文本。
    void preparePassword(HWND owner, int i, HWND input, const Fonts& f) {
        mask_ = static_cast<wchar_t>(send(input,EM_GETPASSWORDCHAR));
        const auto label = L"显示"+textOf(widget(owner,700+i));
        child(owner,L"BUTTON",label.c_str(),WS_CHILD | WS_TABSTOP | BS_OWNERDRAW,controlId(firstEye+i),f.body);
    }

    // 所有矩形采用当前窗口的物理像素，只移动同一批原生控件，跨 DPI 时保留输入和选择。
    void layout(HWND window, const Fonts& f, RECT client, auto&& placeControl) {
        arrange(client,f);
        auto position = [&](int id, RECT r, HFONT font) {
            HWND handle = widget(window,id);
            send(handle,WM_SETFONT,reinterpret_cast<WPARAM>(font),FALSE);
            placeControl(controlId(id),r.left,r.top,r.right-r.left,r.bottom-r.top);
        };
        for (int i=firstField(); i<fieldEnd(); ++i) {
            RECT r = fields[i].box;
            const int id = 500+int(i);
            if (!isFile(i)) position(700+int(i),fields[i].label,f.bodyBold);
            if (isFile(i)) position(id,r,f.body);
            else {
                const int eye = firstEye+int(i);
                if (widget(window,eye)) {
                    RECT hit{r.right-f.px(39),r.top+f.px(3),r.right-f.px(4),r.bottom-f.px(3)};
                    position(eye,hit,f.body);
                    r.right = hit.left;
                } else r.right -= f.px(10);
                const int y = (r.top+r.bottom-f.inputLineHeight)/2;
                position(id,{r.left+f.px(12),y,r.right,y+f.inputLineHeight},f.input);
                send(widget(window,id),EM_SETMARGINS,EC_LEFTMARGIN | EC_RIGHTMARGIN,0);
            }
        }
        if (step==SetupStep::remoteCreate) position(remoteTarget,fields[0].box,f.small);
        position(createSubmit,submit,f.bodyBold);
        position(createBack,cancel,f.body);
        position(feedbackId,feedback,f.caption);
    }

    void paint(HDC dc, RECT client, const Fonts& f, std::wstring_view title) const {
        fill(dc,client,VaultLanding::canvas);
        draw(dc,title,heading,f.title,ink);
        roundBox(dc,card,f.px(22),white,border);
        if (creating()) fill(dc,divider,border);
        for (int i=firstField(); i<fieldEnd(); ++i) {
            if (!isFile(i))
                roundBox(dc,fields[i].box,f.px(16),white,fieldBorder);
        }
    }

    bool drawItem(const DRAWITEMSTRUCT& item, const Fonts& f) const {
        const int id = int(item.CtlID)-controlId(0);
        HDC dc = item.hDC;
        RECT r = item.rcItem;
        if (id == feedbackId) {
            fill(dc,r,white);
            drawTextBlock(dc,textOf(item.hwndItem),r,f.caption,feedbackIsError_ ? RGB(139,59,43) : secondary,DT_WORDBREAK|DT_VCENTER);
        } else if (id==remoteTarget) {
            fill(dc,r,white);
            RECT label=r;
            label.bottom=(r.top+r.bottom)/2;
            draw(dc,L"WebDAV 目录",label,f.bodyBold,ink);
            r.top=label.bottom;
            draw(dc,compactLocation(dc,textOf(item.hwndItem),r.right-r.left,f.small),r,f.small,secondary);
        } else if (id>=700 && id<706) {
            fill(dc,r,white);
            draw(dc,textOf(item.hwndItem),r,f.bodyBold,ink);
        } else if (id>=firstEye && id<firstEye+6) {
            const auto edit = widget(GetParent(item.hwndItem),500+id-firstEye);
            fill(dc,r,white);
            drawPasswordEye(dc,r,f,send(edit,EM_GETPASSWORDCHAR)==0,green);
        } else if (local() && id==500) {
            fill(dc,r,white);
            const int size=r.bottom-r.top;
            RECT tile{r.left,r.top,r.left+size,r.bottom};
            roundBox(dc,tile,f.px(14),tint,tint);
            draw(dc,L"\uE8B7",tile,f.featureIcons,green,DT_CENTER);
            const int inset=std::max(0,(size-f.px(40))/2);
            RECT browse{r.right-f.px(80),r.top+inset,r.right,r.bottom-inset};
            roundBox(dc,browse,f.px(15),item.itemState & ODS_SELECTED ? tint : white,
                     border);
            draw(dc,L"浏览…",browse,f.body,greenDark,DT_CENTER);
            RECT label{tile.right+f.px(14),r.top,browse.left-f.px(10),r.top+size/2};
            draw(dc,L"保存位置",label,f.section,ink);
            RECT path{label.left,label.bottom,label.right,r.bottom};
            draw(dc,compactLocation(dc,textOf(item.hwndItem),path.right-path.left,f.small),path,f.small,secondary);
        } else return false;
        return true;
    }

    // 窗口失活时恢复遮罩，不从 EDIT 取出口令；按钮的辅助功能名称与当前操作一致。
    void reveal(HWND window, int i, bool show) const {
        HWND edit = widget(window,500+i), eye = widget(window,firstEye+i);
        if (!eye || (send(edit,EM_GETPASSWORDCHAR)==0)==show) return;
        send(edit,EM_SETPASSWORDCHAR,show ? 0 : mask_);
        const auto label = (show ? L"隐藏" : L"显示")+textOf(widget(window,700+i));
        SetWindowTextW(eye,label.c_str());
        InvalidateRect(edit,nullptr,TRUE);
        InvalidateRect(eye,nullptr,FALSE);
    }

    // 显隐、焦点和编辑反馈共用字段处理；提交和返回交给各自的页面或弹窗。
    void handleField(HWND window, int id, int notification) {
        const int eye = id-firstEye;
        if (eye>=firstField() && eye<fieldEnd() && notification==BN_CLICKED) {
            HWND input = widget(window,500+eye);
            // 空密码框仍将下一次输入显示为圆点；有内容时只切换被点击的字段。
            if (GetWindowTextLengthW(input)) reveal(window,eye,send(input,EM_GETPASSWORDCHAR)!=0);
            SetFocus(input);
            return;
        }
        const int field = id-500;
        if (field<firstField() || field>=fieldEnd()) return;
        if (notification==EN_CHANGE) {
            if ((!local() || field==errorField || (errorField==2 && field==1)) &&
                GetWindowTextLengthW(widget(window,feedbackId))) setFeedback(window,-1,L"");
            if (!GetWindowTextLengthW(widget(window,id))) reveal(window,field,false);
        }
    }

    // 反馈控件在预留区域之间移动，报错和清除均不重新布局表单。读屏与画面共用文字。
    void setFeedback(HWND window,int field,LPCWSTR message,bool isError=true) {
        errorField = field;
        feedbackIsError_=isError;
        HWND hint = widget(window,feedbackId);
        if (creating() && field>=0) {
            feedback=fields[field].hint;
            SetWindowPos(hint,nullptr,feedback.left,feedback.top,feedback.right-feedback.left,feedback.bottom-feedback.top,
                         SWP_NOZORDER|SWP_NOACTIVATE);
        }
        SetWindowTextW(hint,message);
    }

    // 只在表单内核对输入。目标文件的最终冲突由存储层的原子发布判断。
    bool validate(HWND window, bool hasPath=false) {
        auto reject = [&](int field, LPCWSTR message) {
            setFeedback(window,field,message);
            SetFocus(widget(window,500+field));
            return false;
        };
        if (serverFields()) {
            const auto address=textOf(widget(window,500));
            if (!address.starts_with(L"https://") && !address.starts_with(L"http://"))
                return reject(0,L"请输入完整的 WebDAV 地址。");
            return true;
        }
        if (step==SetupStep::unlock) {
            if (!GetWindowTextLengthW(widget(window,503))) return reject(3,L"请输入主密码或恢复密钥。");
            return true;
        }
        if (local() && !hasPath) return reject(0,L"请点击「浏览」选择保存位置。");
        const int first=local() ? 1 : firstField(), second=first+1;
        if (!GetWindowTextLengthW(widget(window,500+first))) return reject(first,L"请输入主密码。");
        if (!GetWindowTextLengthW(widget(window,500+second))) return reject(second,L"请再次输入主密码。");
        auto password=textOf(widget(window,500+first)), confirm=textOf(widget(window,500+second));
        const bool match=password==confirm;
        SecureZeroMemory(password.data(),password.size()*sizeof(wchar_t));
        SecureZeroMemory(confirm.data(),confirm.size()*sizeof(wchar_t));
        if (!match) return reject(second,L"两次输入的主密码不一致。");
        return true;
    }

private:
    static constexpr int extraPasswordRow=106;
    // 文件身份行与解锁页对齐。宽窗并列输入两次密码，窄窗顺排；极矮窗口保留并排以容纳错误。
    void arrangeCreate(RECT bounds,const Fonts& f) {
        auto px=[&](int n){ return f.px(n); };
        const int height=bounds.bottom-bounds.top;
        const bool compact=height<px(this->height());
        const bool stacked=bounds.right-bounds.left<px(540) && height>=px(this->height()+extraPasswordRow);
        const int pad=px(compact ? 10 : VaultLanding::cardPadding);
        const int gap=px(compact ? 6 : 14);
        heading={bounds.left,bounds.top,bounds.right,bounds.top+px(compact ? 28 : 34)};
        card={bounds.left,bounds.top+px(compact ? 36 : VaultLanding::titleSpace),bounds.right,bounds.bottom};
        const int left=card.left+pad, end=card.right-pad;
        fields[0].box={left,card.top+pad,end,card.top+pad+px(compact ? 38 : 48)};
        // 路径提示与文件名对齐。紧凑窗口也为每一行的校验结果预留完整行高。
        const auto& file=fields[0].box;
        fields[0].hint={left+file.bottom-file.top+px(14),file.bottom+px(2),end,file.bottom+px(compact ? 24 : 32)};
        const int line=fields[0].hint.bottom+gap;
        divider={left,line,end,line+1};
        const int fieldHeight=px(compact ? 32 : VaultLanding::inputHeight);
        int y=divider.bottom+gap;
        const int mid=(left+end)/2;
        const int first=local() ? 1 : firstField();
        for (int i : {first,first+1}) {
            const int x=!stacked && i!=first ? mid+gap/2 : left;
            const int right=!stacked && i==first ? mid-gap/2 : end;
            fields[i].label={x,y,right,y+px(compact ? 20 : 24)};
            const int top=fields[i].label.bottom+px(3);
            fields[i].box={x,top,right,top+fieldHeight};
            const int below=fields[i].box.bottom;
            fields[i].hint={x,below+px(2),right,below+px(24)};
            if (stacked) y=fields[i].hint.bottom+gap;
        }
        feedback=fields[errorField<0 ? 0 : errorField].hint;
        const int bottom=card.bottom-pad;
        submit={end-px(108),bottom-fieldHeight,end,bottom};
        cancel={submit.left-px(92),submit.top,submit.left-px(8),bottom};
    }
    static constexpr COLORREF fieldBorder = RGB(164,183,176);
    bool feedbackIsError_{true};
    wchar_t mask_{};
};
}
