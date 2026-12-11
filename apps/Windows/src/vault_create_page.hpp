#pragma once
// 主窗口内的新建页面持有本次选址和表单错误。密码只留在受保护的原生控件中，退出时清空。
#include "vault_setup_panel.hpp"
#include "edit_hint.hpp"
#include <commdlg.h>
#include <optional>

namespace pb::ui {
struct VaultCreatePage {
    VaultSetupPanel panel{SetupStep::local};
    std::wstring path;
    bool active{}, picking{};
    static constexpr std::array ids{500,701,501,601,702,502,602,VaultSetupPanel::feedbackId,
                                    VaultSetupPanel::createBack,VaultSetupPanel::createSubmit};
    static constexpr auto pathHint = L"选择 .pbsync 文件的保存位置";

    // 所有字段都是主窗口子控件，按画面顺序创建，沿用主窗口的 Tab、缩放和焦点处理。
    void install(HWND window,const Fonts& f) {
        constexpr DWORD button=WS_CHILD | WS_TABSTOP | BS_OWNERDRAW;
        constexpr std::array labels{L"保存位置",L"主密码",L"确认主密码"};
        for (int i=0;i<3;++i) {
            if (!i) child(window,L"BUTTON",pathHint,button,500,f.body);
            else {
                child(window,L"STATIC",labels[i],WS_CHILD | SS_OWNERDRAW,700+i,f.bodyBold);
                auto edit=child(window,L"EDIT",nullptr,WS_CHILD | WS_TABSTOP | ES_PASSWORD | ES_AUTOHSCROLL,500+i,f.input);
                send(edit,EM_LIMITTEXT,4096);
                setEditHint(edit,i==1 ? L"请设置主密码" : L"请再次输入主密码");
                panel.preparePassword(window,i,edit,f);
            }
        }
        child(window,L"STATIC",nullptr,WS_CHILD | SS_OWNERDRAW,panel.feedbackId,f.caption);
        child(window,L"BUTTON",L"返回",button,panel.createBack,f.body);
        child(window,L"BUTTON",L"创建保险库",button,panel.createSubmit,f.bodyBold);
    }

    // 内容与解锁页使用相同的最大宽度，在品牌区下方居中。紧凑窗口由表单布局压缩行距。
    RECT bounds(RECT frame,const Fonts& f) const {
        return panel.bounds(frame,f);
    }

    void mask(HWND window) const {
        for (int i : {1,2}) panel.reveal(window,i,false);
    }

    // 系统对话框只负责选址，取消保留草稿。锁屏在嵌套消息循环内作废页面后丢弃选址结果。
    std::optional<std::wstring> chooseLocation(HWND window) {
        std::array<wchar_t,32768> file{};
        lstrcpynW(file.data(), path.empty() ? L"我的保险库.pbsync" : path.c_str(), int(file.size()));
        OPENFILENAMEW picker{};
        picker.lStructSize = sizeof(picker);
        picker.hwndOwner = window;
        picker.lpstrTitle = L"选择保险库保存位置";
        picker.lpstrFilter = L"PB Sync 保险库 (*.pbsync)\0*.pbsync\0";
        picker.lpstrDefExt = L"pbsync";
        picker.lpstrFile = file.data();
        picker.nMaxFile = DWORD(file.size());
        picker.Flags = OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
        picking=true;
        const bool accepted=GetSaveFileNameW(&picker)!=FALSE;
        picking=false;
        if (active && accepted) return std::wstring(file.data());
        if (active && CommDlgExtendedError()) throw Fault("无法打开文件选择器，请重新选择保存位置。");
        return {};
    }

    // 锁屏也可能发生在系统文件选择器的嵌套消息循环内，作废选址并释放草稿与编辑撤销记录。
    void clear(HWND window) {
        active=false;
        if (picking) {
            HWND popup=GetLastActivePopup(window);
            if (GetWindow(popup,GW_OWNER)==window) PostMessageW(popup,WM_CLOSE,0,0);
        }
        mask(window);
        for (int id : {501,502}) {
            SetDlgItemTextW(window,id,L"");
            send(GetDlgItem(window,id),EM_EMPTYUNDOBUFFER);
        }
        path.clear();
        SetDlgItemTextW(window,500,pathHint);
        panel.setFeedback(window,-1,L"");
    }
};
}
