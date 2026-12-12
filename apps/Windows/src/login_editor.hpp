#pragma once
// 密码库详情栏的原生编辑控件、会话草稿和提交状态。宿主负责导航、锁定及刷新列表。
#include "edit_hint.hpp"
#include "library_view.hpp"
#include "login_actions.hpp"
#include "password_action_icon.hpp"

namespace pb::ui {
class LoginEditor {
public:
    enum { title=180, website, username, password, notes, generate, save, cancel, eye, message };
    bool active{}, revealed{};
    std::optional<UnconfirmedCommit> pending;

    // 编辑器使用独立控件，密码只暂存在遮罩输入框中。备注支持多行和滚动。
    void install(HWND host,const Fonts& f,auto& controls) {
        constexpr std::array hints{L"请输入标题",L"例如 https://example.com",L"请输入用户名",L"请输入密码",L"可填写备注"};
        for (int id=title;id<=notes;++id) {
            DWORD style=id==notes ? ES_MULTILINE|ES_AUTOVSCROLL|ES_WANTRETURN : ES_AUTOHSCROLL;
            HWND input=child(host,L"EDIT",nullptr,WS_CHILD|WS_TABSTOP|style|(id==password ? ES_PASSWORD : 0),id,f.input);
            controls.emplace(id,input);
            setEditHint(input,hints[id-title]);
            send(input,EM_LIMITTEXT,id==password ? 4096 : 32768);
        }
        mask_=send(GetDlgItem(host,password),EM_GETPASSWORDCHAR);
        for (auto [id,label] : {std::pair{generate,L"生成密码"},{save,L"保存"},{cancel,L"取消"},{eye,L"显示密码"}})
            controls.emplace(id,child(host,L"BUTTON",label,WS_CHILD|WS_TABSTOP|BS_OWNERDRAW,id,f.body));
        controls.emplace(message,child(host,L"STATIC",nullptr,WS_CHILD|SS_LEFT|SS_NOPREFIX,message,f.small));
        // 原生 Tab 顺序跟随表单行，显隐和生成紧邻密码输入框。
        HWND after=GetDlgItem(host,title);
        for (int id : {website,username,password,eye,generate,notes,cancel,save}) {
            HWND next=GetDlgItem(host,id);
            SetWindowPos(next,after,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOACTIVATE);
            after=next;
        }
    }

    void start(HWND host,Entry& entry) {
        id_=entry.id;
        revision_=entry.revision;
        const std::array values{&entry.title,&entry.url,&entry.username,&entry.password,&entry.notes};
        for (size_t i=0;i<values.size();++i) {
            auto text=wide(*values[i]);
            WipeBuffer wipe{text};
            HWND input=GetDlgItem(host,title+static_cast<int>(i));
            SetWindowTextW(input,text.c_str());
            send(input,EM_EMPTYUNDOBUFFER);
        }
        active=true;
    }

    // 新增和编辑共用原生密码框；点击眼睛只改变字符遮罩，保留草稿与窗口预览。
    void mask(HWND host,bool show) {
        revealed=show;
        send(GetDlgItem(host,password),EM_SETPASSWORDCHAR,show ? 0 : mask_);
        SetWindowTextW(GetDlgItem(host,eye),show ? L"隐藏密码" : L"显示密码");
        InvalidateRect(GetDlgItem(host,password),nullptr,FALSE);
        InvalidateRect(GetDlgItem(host,eye),nullptr,FALSE);
    }

    // 返回、锁定和保存成功时连同原生撤销记录一起丢弃，远端提交身份不跨会话复用。
    void close(HWND host) {
        if (!active) return;
        active=false;
        mask(host,false);
        for (int id=title;id<=notes;++id) {
            HWND input=GetDlgItem(host,id);
            SetWindowTextW(input,L"");
            send(input,EM_EMPTYUNDOBUFFER);
        }
        pending.reset();
        SetWindowTextW(GetDlgItem(host,message),L"");
        id_.clear();
        revision_.clear();
        SetWindowTextW(GetDlgItem(host,save),L"保存");
    }

    // 保留开始编辑时的修订；服务端回执不明时只核对原提交，避免重试重复创建。
    bool submit(HWND host,Vault& vault,std::string& selected) {
        try {
            if (pending) {
                if (vault.confirmed(*pending)) return true;
                SetWindowTextW(GetDlgItem(host,message),L"尚未确认本次保存，请稍后再核对。");
                return false;
            }
            Entry entry;
            WipeBuffer wipe{entry.password};
            entry.kind="login";
            entry.id=id_;
            entry.revision=revision_;
            std::array values{&entry.title,&entry.url,&entry.username,&entry.password,&entry.notes};
            for (size_t i=0;i<values.size();++i) {
                auto text=textOf(GetDlgItem(host,title+static_cast<int>(i)));
                WipeBuffer clear{text};
                *values[i]=utf8(text);
            }
            selected=vault.save(entry);
            return true;
        } catch (const UnconfirmedCommit& e) {
            pending=e;
            SetWindowTextW(GetDlgItem(host,message),wide(e.what()).c_str());
            SetWindowTextW(GetDlgItem(host,save),L"核对保存");
        } catch (const std::exception& e) {
            SetWindowTextW(GetDlgItem(host,message),wide(e.what()).c_str());
        }
        return false;
    }

    // 用 EDIT 实际折行数决定高度。超出可见上限才显示滚动条，普通键入不重排表单。
    bool fitNotes(HWND input) {
        const int lines=static_cast<int>(send(input,EM_GETLINECOUNT));
        const bool overflow=lines>noteCapacity_;
        int wrappedLines=lines;
        if (overflow!=bool(GetWindowLongPtrW(input,GWL_STYLE)&WS_VSCROLL)) {
            ShowScrollBar(input,SB_VERT,overflow);
            wrappedLines=static_cast<int>(send(input,EM_GETLINECOUNT));
        }
        const int rows=std::clamp(wrappedLines,minNoteRows,noteCapacity_);
        if (rows==noteRows_) return false;
        noteRows_=rows;
        return true;
    }

    // 操作区跟随备注，底部另留校验消息空间。上限同时受窗口高度和当前字体行高约束。
    void layout(RECT area,const Fonts& f,auto&& place) {
        auto px=[&](int n){return f.px(n);};
        int left=area.left+px(28),right=area.right-px(28),top=area.top+px(12);
        heading_={left,top,right,top+px(38)};
        top=heading_.bottom+px(14);
        const int height=px(38), gap=px(12);
        for (int id=title;id<=notes;++id) {
            RECT box{left+px(62),top,right,top+height};
            if (id==notes) {
                const int freeHeight=area.bottom-top-px(108);
                noteCapacity_=std::clamp(freeHeight/f.inputLineHeight,minNoteRows,maxNoteRows);
                box.bottom=top+std::min(noteRows_,noteCapacity_)*f.inputLineHeight+2*px(8);
            }
            if (id==password) {
                const int size=height-2*px(2);
                place(generate,{right-px(3)-size,top+px(2),right-px(3),box.bottom-px(2)});
                place(eye,{right-px(5)-2*size,top+px(2),right-px(5)-size,box.bottom-px(2)});
            }
            boxes_[id-title]=box;
            RECT field=box;
            InflateRect(&field,-px(10),-px(id==notes ? 8 : 6));
            if (id!=notes) {
                field.top=top+(height-f.inputLineHeight)/2;
                field.bottom=field.top+f.inputLineHeight;
            }
            if (id==password) field.right=right-2*(height-2*px(2))-px(8);
            place(id,field);
            top=box.bottom+gap;
        }
        const int footer=boxes_.back().bottom+px(14),bottom=footer+px(36);
        place(cancel,{right-px(176),footer,right-px(108),bottom});
        place(save,{right-px(100),footer,right,bottom});
        place(message,{boxes_.back().left,bottom+px(6),right,area.bottom-px(6)});
    }

    void paint(HDC dc,const Fonts& f) const {
        draw(dc,id_.empty() ? L"新增密码" : L"编辑密码",heading_,f.title,ink);
        constexpr std::array labels{L"标题",L"网站",L"用户名",L"密码",L"备注"};
        for (size_t i=0;i<labels.size();++i) {
            RECT r=boxes_[i];
            roundBox(dc,r,f.px(14),white,border);
            draw(dc,labels[i],{heading_.left,r.top,r.left-f.px(6),r.top+f.px(38)},f.small,secondary);
        }
    }

    void paintAction(const DRAWITEMSTRUCT& button,const Fonts& f) const {
        const auto id=static_cast<int>(button.CtlID);
        const auto dc=button.hDC;
        const auto r=button.rcItem;
        fill(dc,r,white);
        if (id==eye) { drawPasswordEye(dc,r,f,revealed,green); return; }
        const bool primary=id==save,disabled=button.itemState&ODS_DISABLED,pressed=button.itemState&ODS_SELECTED;
        if (id==generate) {
            if (pressed) roundBox(dc,r,f.px(12),tint,tint);
            drawPasswordIcon(dc,r,f,PasswordIcon::dice,disabled ? secondary : greenDark);
            return;
        }
        if (!primary) {
            roundBox(dc,r,f.px(14),pressed ? tint : soft,pressed ? tint : soft);
            draw(dc,textOf(button.hwndItem),r,f.body,secondary,DT_CENTER);
            return;
        }
        const COLORREF face=disabled ? soft : pressed ? greenDark : green;
        roundBox(dc,r,f.px(14),face,face);
        const auto label=textOf(button.hwndItem);
        const auto tone=disabled ? secondary : white;
        const int iconWidth=f.px(16), spacing=f.px(6);
        const int start=(r.right+r.left-iconWidth-spacing-measureText(dc,label,0,f.bodyBold).cx)/2;
        drawPasswordIcon(dc,{start,r.top,start+iconWidth,r.bottom},f,PasswordIcon::done,tone);
        draw(dc,label,{start+iconWidth+spacing,r.top,r.right,r.bottom},f.bodyBold,tone);
    }
private:
    static constexpr int minNoteRows=2,maxNoteRows=6;
    int noteRows_=minNoteRows,noteCapacity_=maxNoteRows;
    std::string id_,revision_;
    WPARAM mask_{};
    RECT heading_{};
    std::array<RECT,5> boxes_{};
};
}
