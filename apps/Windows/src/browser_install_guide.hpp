#pragma once
// 三种浏览器共用安装向导。系统对话框继续派发宿主消息，完成页必须由真实同步回执触发。
#include "browser_setup.hpp"
#include "browser_extension_picker.hpp"
#include "browser_guide_view.hpp"
#include <commctrl.h>
#include <shellapi.h>
#include <functional>
#include <cstring>
#include <exception>

namespace pb {
enum class GuideResult { closed, renew };

namespace install_guide {
enum class Page { start, load, wait, direct, resume, paired, done, expired };

// 仅按用户点击复制公开的管理页地址或本地目录；系统取得内存所有权后，调用方不再释放该内存。
inline bool copyPublicText(HWND owner, const std::wstring& text) {
    const size_t bytes = (text.size() + 1) * sizeof(wchar_t);
    HGLOBAL memory = GlobalAlloc(GMEM_MOVEABLE, bytes);
    if (!memory) return false;
    bool copied = false;
    if (auto data = GlobalLock(memory)) {
        std::memcpy(data, text.c_str(), bytes);
        GlobalUnlock(memory);
        if (OpenClipboard(owner)) {
            copied = EmptyClipboard() && SetClipboardData(CF_UNICODETEXT, memory);
            CloseClipboard();
        }
    }
    if (!copied) GlobalFree(memory);
    return copied;
}

struct Guide {
    HWND owner;
    const BrowserTarget& target;
    const Path& exe;
    Path selection;
    const std::function<BrowserProgress()>& progress;
    const std::function<bool(bool)>& setDirect;
    const bool firefox = std::string_view(target.channel) == "firefox";
    ExtensionPicker picker{exe, firefox};
    std::wstring name{target.name};
    Page page = Page::start;
    GuideView view{};
    std::exception_ptr failure{};

    // 每步只列当前浏览器可执行的操作。页面进度是操作提示，完成状态由认证同步回执决定。
    void display(Page next) {
        page = next;
        GuidePage content{};
        const auto loadLabel = std::string_view(target.channel) == "edge" ? L"加载解压缩的扩展" : L"加载未打包的扩展程序";
        switch (page) {
        case Page::start:
            content.step = 1;
            content.heading = L"打开扩展管理页";
            content.body = L"在要同步书签的 " + name + L" 配置中打开扩展管理页。如果打开的是新标签页，将下方地址粘贴到地址栏并回车。";
            content.path = target.managementPage;
            content.actions[0] = {openManager,L"复制地址并打开 " + name};
            content.actions[1] = {directConnect,L"已安装，直接连接"};
            break;
        case Page::load:
            content.step = 2;
            content.heading = L"加载 Gsync 扩展";
            content.body = firefox ? L"在「此 Firefox」中点「临时加载附加组件」。Gsync 会选择下方清单文件。若选择框仍打开，可复制路径并粘贴到文件名栏。重启 Firefox 后需重新加载。"
                : std::wstring(L"开启开发者模式，然后点「") + loadLabel + L"」。Gsync 会选择下方目录。若选择框仍打开，可复制路径并粘贴到文件夹栏。";
            content.path = selection.native();
            content.actions[0] = {selectedFolder,firefox ? L"已选择清单文件" : L"已选择文件夹"};
            content.actions[1] = {copyFolder,firefox ? L"复制清单路径" : L"复制扩展目录"};
            content.actions[2] = {openManager,L"重新打开管理页"};
            break;
        case Page::wait: case Page::direct: case Page::resume: case Page::paired:
            content.step = 3;
            content.heading = page == Page::paired ? L"已配对，正在同步书签" : L"等待 " + name + L" 连接";
            if (page == Page::resume) content.body = L"保持上次配对的浏览器配置打开，等待自动同步。";
            if (page == Page::wait) content.body = L"正在等待扩展首次同步。";
            if (page == Page::paired) content.body = L"请保持保险库解锁，等待书签同步完成。";
            else {
                content.body += L"在目标配置中打开 Gsync 扩展，选择「本机配对」，点击「同步收藏夹」。";
                if (firefox) content.body += L" 重启 Firefox 后请重新临时加载扩展。";
            }
            content.actions[0] = {openBrowser,L"打开 " + name};
            content.actions[1] = {back,L"查看安装步骤"};
            break;
        case Page::done:
            content.step = 3;
            content.heading = L"已连接 " + name + L"，书签同步完成";
            content.body = L"以后打开 Gsync 并解锁保险库，即可继续同步。";
            if (firefox) content.body += L" 重启 Firefox 后，请重新临时加载扩展。";
            content.actions[0] = {closeGuide,L"完成"};
            break;
        case Page::expired:
            content.step = 3;
            content.heading = L"本次连接邀请已过期";
            content.body = L"重新连接可获取新的十分钟邀请。已经安装并启用的扩展可以直接连接。";
            content.actions[0] = {renew,L"重新连接"};
            break;
        }
        view.show(std::move(content));
    }

    // 仅允许普通启动或打开固定管理页，扩展自身的页面不能从桌面直接导航。
    bool launch(bool manager) {
        const auto url = manager ? target.managementPage : nullptr;
        if (reinterpret_cast<INT_PTR>(ShellExecuteW(view.window,L"open",exe.c_str(),url,nullptr,SW_SHOWNORMAL)) <= 32) {
            SetDlgItemTextW(view.window,GuideView::feedbackLabel,L"无法打开浏览器，请确认能正常启动后重试。");
            return false;
        }
        return true;
    }

    void action(Action chosen) {
        switch (chosen) {
        case openManager: {
            const bool copied = copyPublicText(view.window,target.managementPage);
            if (!launch(true)) break;
            setDirect(false);
            display(Page::load);
            if (!copied) {
                const auto hint = std::wstring(L"剪贴板正忙，可手动输入 ") + target.managementPage;
                SetDlgItemTextW(view.window,GuideView::feedbackLabel,hint.c_str());
            }
            break;
        }
        case directConnect:
            display(setDirect(true) ? Page::resume : Page::direct);
            break;
        case openBrowser: launch(false); break;
        case copyFolder:
            SetDlgItemTextW(view.window,GuideView::feedbackLabel,copyPublicText(view.window,selection.native())
                ? L"路径已复制，可粘贴到浏览器的选择框。" : L"剪贴板正忙，可选择上方路径手动复制。");
            break;
        case selectedFolder: display(Page::wait); break;
        case back: setDirect(false); display(Page::load); break;
        case renew: case closeGuide: EndDialog(view.window,chosen); break;
        }
    }

    void tick() {
        const auto state = progress();
        if (state == BrowserProgress::idle) EndDialog(view.window,closeGuide);
        else if (state == BrowserProgress::synced && page != Page::done) display(Page::done);
        else if (state == BrowserProgress::expired && page != Page::expired) display(Page::expired);
        else if (state == BrowserProgress::paired && page != Page::paired) display(Page::paired);
        else if (state == BrowserProgress::waiting && page == Page::load && picker.select(selection)) display(Page::wait);
    }

    // 由系统运行模态消息循环。异常在关闭对话框后交还宿主，避免跨越 Win32 回调栈。
    static INT_PTR CALLBACK procedure(HWND dialog, UINT message, WPARAM w, LPARAM l) {
        auto* guide = reinterpret_cast<Guide*>(GetWindowLongPtrW(dialog,DWLP_USER));
        if (message == WM_INITDIALOG) {
            guide = reinterpret_cast<Guide*>(l);
            SetWindowLongPtrW(dialog,DWLP_USER,l);
        }
        if (!guide) return FALSE;
        auto& view = guide->view;
        try {
            switch (message) {
            case WM_INITDIALOG: {
                SetWindowTextW(dialog,(L"连接 " + guide->name + L" 收藏夹").c_str());
                view.create(dialog);
                RECT anchor{};
                GetWindowRect(guide->owner,&anchor);
                view.position(anchor,true);
                prepareWindowCorners(dialog);
                guide->display(Page::start);
                if (!SetTimer(dialog,1,200,nullptr)) throw Fault("无法监听浏览器连接进度。");
                SetFocus(GetDlgItem(dialog,IDOK));
                return FALSE;
            }
            case WM_TIMER: if (w == 1) guide->tick(); return TRUE;
            case WM_COMMAND: {
                if (LOWORD(w) == IDCANCEL) { EndDialog(dialog,closeGuide); return TRUE; }
                const auto it = std::find(view.buttons.begin(),view.buttons.end(),LOWORD(w));
                if (HIWORD(w) != BN_CLICKED || it == view.buttons.end()) return FALSE;
                const auto& button = view.page.actions[it-view.buttons.begin()];
                if (!button.label.empty()) guide->action(button.action);
                return TRUE;
            }
            case WM_CLOSE: EndDialog(dialog,closeGuide); return TRUE;
            case WM_DPICHANGED:
                view.fonts.set(LOWORD(w));
                view.position(*reinterpret_cast<RECT*>(l),false);
                view.layout();
                return TRUE;
            case WM_DRAWITEM: view.drawLabel(*reinterpret_cast<DRAWITEMSTRUCT*>(l)); return TRUE;
            case WM_NOTIFY: {
                const auto& item = *reinterpret_cast<NMCUSTOMDRAW*>(l);
                if (item.hdr.code != NM_CUSTOMDRAW || item.dwDrawStage != CDDS_PREPAINT) return FALSE;
                view.drawButton(item);
                SetWindowLongPtrW(dialog,DWLP_MSGRESULT,CDRF_SKIPDEFAULT);
                return TRUE;
            }
            case WM_CTLCOLORSTATIC:
                if (reinterpret_cast<HWND>(l) == GetDlgItem(dialog,GuideView::pathField)) {
                    SetTextColor(reinterpret_cast<HDC>(w),ui::ink);
                    SetBkColor(reinterpret_cast<HDC>(w),ui::soft);
                    return reinterpret_cast<INT_PTR>(view.pathBrush);
                }
                return FALSE;
            case WM_PAINT: view.paint(); return TRUE;
            case WM_ERASEBKGND: return TRUE;
            }
        } catch (...) {
            guide->failure = std::current_exception();
            EndDialog(dialog,closeGuide);
            return TRUE;
        }
        return FALSE;
    }
};
}

// 系统对话框负责禁用和恢复宿主。无菜单、默认对话框类和空标题分别由模板末尾的三个零字表示。
inline GuideResult showBrowserInstallGuide(HWND owner, const BrowserTarget& target, const Path& exe, const Path& directory,
        const std::function<BrowserProgress()>& progress, const std::function<bool(bool)>& setDirect) {
    const auto path = std::string_view(target.channel) == "firefox" ? directory / L"manifest.json" : directory;
    install_guide::Guide guide{owner,target,exe,path,progress,setDirect};
    struct alignas(DWORD) Template { DLGTEMPLATE dialog; WORD menu, windowClass, title; };
    Template form{};
    form.dialog.style = WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_CLIPCHILDREN | DS_MODALFRAME;
    form.dialog.dwExtendedStyle = WS_EX_COMPOSITED;
    const auto result = DialogBoxIndirectParamW(GetModuleHandleW(nullptr),&form.dialog,owner,
                                               install_guide::Guide::procedure,reinterpret_cast<LPARAM>(&guide));
    if (guide.failure) std::rethrow_exception(guide.failure);
    if (result == -1) throw Fault("无法打开浏览器连接向导。");
    return result == install_guide::renew ? GuideResult::renew : GuideResult::closed;
}
}
