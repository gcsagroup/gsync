#pragma once
// 服务端地址列表只展示已发布的配置。滚动只更换可见行，不切换监听目录。
#include "service_view.hpp"
#include "service_controls.hpp"
#include "shared_directories.hpp"
#include "tray.hpp"
#include <initializer_list>
#include <uxtheme.h>

namespace pb::davhost {
class ConnectionList {
    struct Row { HWND label{}, output{}, copy{}, remove{}; RECT field{}; };
    std::vector<Row> rows_;
    HWND scroll_{}, tips_{};
    int first_{}, visible_{}, wheelDelta_{};
    static constexpr int firstId=1000, stride=4;
    static int outputId(int slot) { return slot ? firstId+slot*stride+1 : 310; }
    static int copyId(int slot) { return slot ? firstId+slot*stride+2 : copyVault; }
    static void position(HWND child,RECT r) { ui::place(child,r.left,r.top,r.right-r.left,r.bottom-r.top); }

    // 图标的悬停提示和读屏共用原生按钮名称。
    void registerTip(HWND button) const {
        TOOLINFOW tool{};
        tool.cbSize=sizeof(tool);
        tool.hwnd=GetParent(button);
        tool.uFlags=TTF_IDISHWND|TTF_SUBCLASS;
        tool.uId=reinterpret_cast<UINT_PTR>(button);
        tool.lpszText=LPSTR_TEXTCALLBACKW;
        if (!ui::send(tips_,TTM_ADDTOOLW,0,reinterpret_cast<LPARAM>(&tool)))
            throw Fault("无法初始化地址按钮提示。");
    }

    void createRow(HWND host,const ServiceFonts& fonts) {
        const int slot=static_cast<int>(rows_.size()), id=firstId+slot*stride;
        constexpr DWORD tab=WS_CHILD|WS_TABSTOP;
        Row row;
        row.label=ui::child(host,L"STATIC",L"",WS_CHILD|SS_CENTERIMAGE|SS_ENDELLIPSIS|SS_NOPREFIX,id,fonts.bodyBold);
        row.output=ui::child(host,L"EDIT",L"",tab|ES_READONLY|ES_AUTOHSCROLL,outputId(slot),fonts.path);
        attachPathEdit(row.output);
        SetWindowTheme(row.output,L"",L"");
        ui::send(row.output,EM_SETMARGINS,EC_LEFTMARGIN|EC_RIGHTMARGIN,0);
        row.copy=ui::child(host,L"BUTTON",copyAddressLabel,tab|BS_OWNERDRAW,copyId(slot),fonts.body);
        row.remove=ui::child(host,L"BUTTON",L"移除目录",tab|BS_OWNERDRAW,id+3,fonts.body);
        registerTip(row.copy);
        registerTip(row.remove);
        rows_.push_back(row);
    }
public:
    static constexpr int scrollbar=319;
    static bool isOutput(int id) { return id==310 || (id>=firstId && id<0x7000 && (id-firstId)%stride==1); }
    static bool isCopy(int id) { return id==copyVault || (id>=firstId && id<0x7000 && (id-firstId)%stride==2); }
    static bool isLabel(int id) { return id>=firstId && id<0x7000 && (id-firstId)%stride==0; }
    std::wstring copyValue(int id) const {
        for (int i=0;i<visible_;++i)
            if (id==copyId(i)) return ui::textOf(rows_[i].output);
        return {};
    }
    // 行按钮按当前可见区映射到配置索引。索引零为永久的 /dav/，无移除操作。
    int removableIndex(int id) const {
        const int offset=id-firstId;
        if (offset<0 || offset%stride!=3 || offset/stride>=visible_) return 0;
        return first_+offset/stride;
    }
    // 布局时将目标索引限制到有效页；提交后显示新地址，取消后回到添加入口。
    void scrollTo(int index) { first_=index; }
    // 提示窗口由宿主拥有。列表滚动时复用同一批已登记的行控件。
    void install(HWND host,std::initializer_list<HWND> buttons) {
        tips_=CreateWindowExW(WS_EX_TOPMOST,TOOLTIPS_CLASSW,nullptr,WS_POPUP|TTS_ALWAYSTIP|TTS_NOPREFIX,
            CW_USEDEFAULT,CW_USEDEFAULT,CW_USEDEFAULT,CW_USEDEFAULT,host,nullptr,GetModuleHandleW(nullptr),nullptr);
        if (!tips_) throw Fault("无法创建地址按钮提示。");
        for (HWND button : buttons) registerTip(button);
    }
    void arrange(HWND host,const ServiceFonts& fonts,const ServiceView& view,const DirectoryList& folders,
                 const std::wstring& base,bool editable,HWND addButton) {
        auto px=[&](int value){return fonts.px(value);};
        const int total=static_cast<int>(folders.size())+1;
        visible_=view.visibleRows;
        first_=IsRectEmpty(&view.scroll) ? 0 : std::clamp(first_,0,total-visible_);
        if (!visible_ || first_>0) {
            if (GetFocus()==addButton) SetFocus(scroll_);
            ShowWindow(addButton,SW_HIDE);
        }
        while (static_cast<int>(rows_.size())<visible_) createRow(host,fonts);
        if (!scroll_) scroll_=ui::child(host,L"SCROLLBAR",nullptr,WS_CHILD|WS_TABSTOP|SBS_VERT,scrollbar,fonts.body);
        if (!IsRectEmpty(&view.scroll)) {
            position(scroll_,view.scroll);
            SCROLLINFO range{sizeof(range),SIF_RANGE|SIF_PAGE|SIF_POS,0,total-1,static_cast<UINT>(visible_),first_,0};
            SetScrollInfo(scroll_,SB_CTL,&range,TRUE);
        } else ShowWindow(scroll_,SW_HIDE);
        for (size_t i=0;i<rows_.size();++i) {
            auto& row=rows_[i];
            if (static_cast<int>(i)>=visible_) {
                for (HWND child : {row.label,row.output,row.copy,row.remove}) ShowWindow(child,SW_HIDE);
                continue;
            }
            const int slot=static_cast<int>(i), index=first_+slot;
            const std::wstring name=index ? folders[index-1].name : L"默认目录";
            const auto address=directoryAddress(base,index ? std::wstring_view(name) : std::wstring_view{});
            // 只在地址变化时更新原生 EDIT，调整大小或刷新布局应保留用户的文本选区。
            if (ui::textOf(row.label)!=name) SetWindowTextW(row.label,name.c_str());
            if (ui::textOf(row.output)!=address) SetWindowTextW(row.output,address.c_str());
            EnableWindow(row.output,!base.empty());
            EnableWindow(row.copy,!base.empty());
            EnableWindow(row.remove,editable && index);
            const auto bounds=view.addressRow(slot,fonts);
            position(row.label,bounds.name);
            row.field=bounds.address;
            const int lineTop=(row.field.top+row.field.bottom-fonts.pathLineHeight)/2;
            position(row.output,{row.field.left+px(11),lineTop,row.field.right-px(10),lineTop+fonts.pathLineHeight});
            position(row.copy,bounds.copy);
            if (index) position(row.remove,bounds.action);
            else {
                ShowWindow(row.remove,SW_HIDE);
                position(addButton,bounds.action);
            }
        }
    }
    void paint(HDC dc,const ui::Fonts& fonts) const {
        for (int i=0;i<visible_;++i) {
            const auto& row=rows_[i];
            const auto surface=fieldColors(row.output,true).surface;
            ui::roundBox(dc,row.field,fonts.px(16),surface,surface);
        }
    }
    int fieldAt(POINT point) const {
        for (int i=0;i<visible_;++i)
            if (PtInRect(&rows_[i].field,point) && IsWindowEnabled(rows_[i].output)) return outputId(i);
        return 0;
    }
    // 原生滚动条同时支持鼠标、键盘和拖动滑块；按完整行滚动，命令始终作用于所见的地址。
    bool scroll(int action) {
        SCROLLINFO info{sizeof(info),SIF_ALL,0,0,0,0,0};
        if (!scroll_ || !(GetWindowLongPtrW(scroll_,GWL_STYLE)&WS_VISIBLE) || !GetScrollInfo(scroll_,SB_CTL,&info)) return false;
        int next=first_;
        switch (action) {
        case SB_LINEUP: --next; break;
        case SB_LINEDOWN: ++next; break;
        case SB_PAGEUP: next-=static_cast<int>(info.nPage); break;
        case SB_PAGEDOWN: next+=static_cast<int>(info.nPage); break;
        case SB_TOP: next=0; break;
        case SB_BOTTOM: next=info.nMax; break;
        case SB_THUMBPOSITION: case SB_THUMBTRACK: next=info.nTrackPos; break;
        default: return false;
        }
        next=std::clamp(next,0,info.nMax-static_cast<int>(info.nPage)+1);
        if (next==first_) return false;
        // 键盘焦点不随控件复用落到另一目录的移除按钮。
        const HWND focus=GetFocus();
        for (int i=0;i<visible_;++i)
            if (focus==rows_[i].copy || focus==rows_[i].remove || focus==rows_[i].output) SetFocus(scroll_);
        first_=next;
        return true;
    }
    bool wheel(int delta) {
        wheelDelta_+=delta;
        int steps=wheelDelta_/WHEEL_DELTA;
        wheelDelta_%=WHEEL_DELTA;
        bool changed=false;
        for (int i=0;i<std::abs(steps);++i) changed=scroll(steps>0 ? SB_LINEUP : SB_LINEDOWN) || changed;
        return changed;
    }
};
}
