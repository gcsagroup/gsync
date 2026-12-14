#pragma once
// 服务窗体的目录配置与页内添加表单。物理位置选择器仅用于设置数据根目录。
#include "server.hpp"
#include "edit_hint.hpp"
#include "service_controls.hpp"
#include "address_popup.hpp"
#include "combo_options.hpp"
#include <shlobj.h>

namespace pb::davhost {
// 监听地址沿用原生下拉的键盘交互，外观和弹层宽度随 DPI 调整。
inline void attachServiceCombo(HWND combo,AddressPopup& popup,const ui::Fonts& fonts) {
    if (!SetWindowSubclass(combo,addressControlProc,1,reinterpret_cast<DWORD_PTR>(&fonts)) || !popup.attach(combo))
        throw Fault("无法初始化下拉框。");
}
inline RECT arrangeServiceCombo(HWND combo,AddressPopup& popup,RECT r,const ui::Fonts& fonts) {
    const int row=std::max(fonts.px(38),ui::comboOptionHeight(fonts));
    popup.arrange(r,fonts);
    ui::send(combo,CB_SETDROPPEDWIDTH,r.right-r.left);
    InflateRect(&r,-fonts.px(6),-fonts.px(5));
    ui::send(combo,CB_SETITEMHEIGHT,0,row);
    ui::send(combo,CB_SETITEMHEIGHT,WPARAM(-1),r.bottom-r.top-2*GetSystemMetricsForDpi(SM_CYEDGE,fonts.dpi));
    r.bottom+=8*row;
    return r;
}

// 选择结果仅用于本机设置。取消不会更改目录列表、活动路由或当前选项。
inline Path pickServiceDirectory(HWND owner,LPCWSTR title) {
    BROWSEINFOW dialog{};
    dialog.hwndOwner=owner;
    dialog.lpszTitle=title;
    dialog.ulFlags=BIF_RETURNONLYFSDIRS|BIF_USENEWUI;
    auto item=SHBrowseForFolderW(&dialog);
    if (!item) return {};
    PWSTR raw{};
    auto result=SHGetNameFromIDList(item,SIGDN_FILESYSPATH,&raw);
    CoTaskMemFree(item);
    if (FAILED(result)) throw Fault("无法读取所选目录。");
    struct Free { PWSTR p; ~Free(){CoTaskMemFree(p);} } release{raw};
    return Path(raw);
}

class DirectoryPanel {
    Path root_;
    DirectoryList folders_;
    HWND name_{}, feedback_{};
    bool available_{}, editing_{}, invalid_{};

    // 仅在配置写入和运行中路由更新成功后，才对界面发布新清单。
    void commit(DirectoryList next,Server* server) {
        auto persist=[&]{saveDirectories(root_,folders_,next);};
        if (server) server->updateDirectories(next,persist);
        else persist();
        folders_=std::move(next);
    }
public:
    static constexpr int add=315, cancel=316, nameInput=317, feedback=318, confirm=320;
    const DirectoryList& folders() const { return folders_; }
    const Path& root() const { return root_; }
    bool editing() const { return editing_; }
    bool available() const { return available_; }
    bool invalid() const { return invalid_; }
    // 建立页内编辑器。控件创建失败由窗体统一处理。
    void install(HWND host,const ServiceFonts& fonts) {
        constexpr DWORD tab=WS_CHILD|WS_TABSTOP;
        ui::child(host,L"BUTTON",L"添加目录",tab|BS_OWNERDRAW,add,fonts.body);
        name_=ui::child(host,L"EDIT",nullptr,tab|ES_AUTOHSCROLL,nameInput,fonts.input);
        ui::setEditHint(name_,L"请输入目录名");
        ui::send(name_,EM_LIMITTEXT,255);
        feedback_=ui::child(host,L"STATIC",nullptr,WS_CHILD|SS_CENTERIMAGE|SS_ENDELLIPSIS|SS_NOPREFIX,feedback,fonts.path);
        ui::child(host,L"BUTTON",L"确认添加",tab|BS_OWNERDRAW,confirm,fonts.body);
        ui::child(host,L"BUTTON",L"取消添加",tab|BS_OWNERDRAW,cancel,fonts.body);
    }
    // 先清除原目录的草稿和地址，避免新目录出错后继续写入上一份清单。
    void load(const Path& root) {
        if (editing_) edit(false);
        available_=false;
        folders_.clear();
        root_=root;
        folders_=loadDirectories(root_);
        available_=true;
    }
    void edit(bool active) {
        editing_=active;
        invalid_=false;
        SetWindowTextW(name_,L"");
        if (active) preview();
    }
    void preview() {
        invalid_=false;
        const auto name=ui::textOf(name_);
        const auto path=name.empty() ? L"/dav/…/" : directoryAddress({},name);
        SetWindowTextW(feedback_,path.c_str());
    }
    void showError(const std::wstring& message) {
        invalid_=true;
        SetWindowTextW(feedback_,message.c_str());
        NotifyWinEvent(EVENT_SYSTEM_ALERT,feedback_,OBJID_CLIENT,CHILDID_SELF);
        SetFocus(name_);
    }
    void addDirectory(Server* server) {
        auto next=folders_;
        appendDirectory(next,ui::textOf(name_));
        commit(std::move(next),server);
    }
    void removeDirectory(int index,Server* server) {
        if (index<=0 || static_cast<size_t>(index)>folders_.size()) return;
        auto next=folders_;
        next.erase(next.begin()+index-1);
        commit(std::move(next),server);
    }
};
}
