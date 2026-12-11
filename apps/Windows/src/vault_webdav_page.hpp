#pragma once
// 主窗的 WebDAV 表单分别持有服务器登录和保险库解锁草稿；切回地址页即清除保险库密码。
#include "vault_setup_panel.hpp"
#include "edit_hint.hpp"

namespace pb::ui {
struct VaultWebDavPage {
    VaultSetupPanel panel{SetupStep::server};
    bool active{}, reconnect{};
    static constexpr int submit=VaultSetupPanel::remoteOffset+VaultSetupPanel::createSubmit;
    static constexpr int back=VaultSetupPanel::remoteOffset+VaultSetupPanel::createBack;
    static constexpr std::array roles{700,500,701,501,702,502,602,703,503,603,704,504,604,705,505,605,
                                      VaultSetupPanel::remoteTarget,719,721,720};
    HWND field(HWND host,int index) const { return panel.widget(host,500+index); }
    LPCWSTR title() const {
        if (panel.step==SetupStep::remoteCreate) return L"新建保险库";
        return panel.serverFields() ? L"WebDAV" : L"解锁保险库";
    }
    LPCWSTR action() const {
        if (panel.step==SetupStep::empty) return L"新建保险库";
        if (panel.step==SetupStep::remoteCreate) return L"创建保险库";
        return panel.step==SetupStep::server ? L"连接" : L"解锁";
    }
    // 独立的 EDIT 避免服务器密码被当作主密码，布局仅显示当前步骤的控件。
    void install(HWND host,const Fonts& f) {
        constexpr std::array names{L"地址",L"用户名",L"密码",L"主密码或恢复密钥",L"主密码",L"确认主密码"};
        constexpr std::array hints{davAddressHint,L"请输入用户名",L"请输入密码",L"请输入主密码或恢复密钥",
                                   L"请设置主密码",L"请再次输入主密码"};
        constexpr DWORD tab=WS_CHILD | WS_TABSTOP;
        for (int i=0;i<int(names.size());++i) {
            child(host,L"STATIC",names[i],WS_CHILD | SS_OWNERDRAW,panel.controlId(700+i),f.bodyBold);
            const bool secret=i>=2;
            HWND input=child(host,L"EDIT",nullptr,tab | ES_AUTOHSCROLL | (secret ? ES_PASSWORD : 0),panel.controlId(500+i),f.input);
            send(input,EM_LIMITTEXT,secret ? 4096 : 32768);
            setEditHint(input,hints[i]);
            if (secret) panel.preparePassword(host,i,input,f);
        }
        child(host,L"STATIC",nullptr,WS_CHILD | SS_OWNERDRAW,panel.controlId(panel.remoteTarget),f.small);
        child(host,L"STATIC",nullptr,WS_CHILD | SS_OWNERDRAW,panel.controlId(panel.feedbackId),f.caption);
        child(host,L"BUTTON",L"返回",tab | BS_OWNERDRAW,back,f.body);
        child(host,L"BUTTON",L"连接",tab | BS_OWNERDRAW,submit,f.bodyBold);
    }
    void show(HWND host,SetupStep step) {
        mask(host);
        panel.step=step;
        for (int i : {3,4,5}) clearField(host,i);
        if (step==SetupStep::remoteCreate)
            SetWindowTextW(panel.widget(host,panel.remoteTarget),textOf(field(host,0)).c_str());
        SetWindowTextW(GetDlgItem(host,submit),action());
        panel.setFeedback(host,-1,L"");
    }
    void open(HWND host,const std::wstring& address,bool fromUnlock) {
        reconnect=fromUnlock;
        SetWindowTextW(field(host,0),address.c_str());
        show(host,SetupStep::server);
        active=true;
    }
    void mask(HWND host) const { for (int i : {2,3,4,5}) panel.reveal(host,i,false); }
    bool revealed(HWND host) const {
        for (int i : {2,3,4,5}) if (!send(field(host,i),EM_GETPASSWORDCHAR)) return true;
        return false;
    }
    // 取消、锁屏或连接成功都丢弃草稿及系统编辑框撤销记录。
    void clear(HWND host) {
        active=false;
        mask(host);
        for (int i=0;i<6;++i) clearField(host,i);
        SetWindowTextW(panel.widget(host,panel.remoteTarget),L"");
        panel.setFeedback(host,-1,L"");
        reconnect=false;
    }
private:
    void clearField(HWND host,int i) const {
        SetWindowTextW(field(host,i),L"");
        send(field(host,i),EM_EMPTYUNDOBUFFER);
    }
};
}
