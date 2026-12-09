#pragma once
// 三种浏览器共用安装向导。系统对话框继续派发宿主消息，完成页必须由真实同步回执触发。
#include "browser_setup.hpp"
#include "browser_extension_picker.hpp"
#include <commctrl.h>
#include <shellapi.h>
#include <functional>
#include <cstring>

namespace pb {
enum class GuideResult { closed, renew };

namespace install_guide {
enum class Page { start, load, wait, paired, done, expired };
enum Action { openManager = 410, directConnect, copyFolder, selectedFolder, back, renew };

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
    std::wstring popup;
    const std::function<BrowserProgress()>& progress;
    const std::function<void()>& resumeFirefox;
    bool firefox = std::string_view(target.channel) == "firefox";
    ExtensionPicker picker{exe, firefox};
    std::wstring name{target.name}, title = L"连接 " + name + L" 收藏夹", openLabel = L"复制地址并打开 " + name;
    const wchar_t* loadLabel = std::string_view(target.channel) == "edge" ? L"加载解压缩的扩展" : L"加载未打包的扩展程序";
    TASKDIALOG_BUTTON start[2]{{openManager, openLabel.c_str()}, {directConnect, L"已安装，直接连接"}};
    TASKDIALOG_BUTTON load[3]{{copyFolder, firefox ? L"复制清单路径" : L"复制扩展目录"},
                              {selectedFolder, firefox ? L"已选择清单文件" : L"已选择文件夹"}, {openManager, L"重新复制管理页地址"}};
    Page page = Page::start;
    std::wstring heading{}, body{};
    TASKDIALOGCONFIG config{};

    void configure(Page next) {
        static constexpr TASKDIALOG_BUTTON wait[]{{directConnect, L"打开扩展并重试"}, {back, L"查看安装步骤"}};
        static constexpr TASKDIALOG_BUTTON expired[]{{renew, L"重新连接"}};
        page = next;
        config = {};
        config.cbSize = sizeof(config);
        config.hwndParent = owner;
        config.dwFlags = TDF_ALLOW_DIALOG_CANCELLATION | TDF_CALLBACK_TIMER | TDF_POSITION_RELATIVE_TO_WINDOW | TDF_SIZE_TO_CONTENT;
        config.dwCommonButtons = TDCBF_CLOSE_BUTTON;
        config.pszWindowTitle = title.c_str();
        config.pszMainIcon = page == Page::expired ? TD_WARNING_ICON : TD_INFORMATION_ICON;
        config.pfCallback = callback;
        config.lpCallbackData = reinterpret_cast<LONG_PTR>(this);
        auto buttons = [&]<size_t N>(const TASKDIALOG_BUTTON (&items)[N]) {
            config.pButtons = items;
            config.cButtons = N;
            config.nDefaultButton = items[0].nButtonID;
        };
        switch (page) {
        case Page::start:
            heading = L"第 1 步 · 打开 " + name + L" 扩展管理页";
            body = L"点击下方按钮打开 " + name + L"。如果没有进入管理页，在地址栏粘贴 " + target.managementPage + L" 并回车。\n\n";
            body += firefox ? L"在「此 Firefox」中点击「临时加载附加组件」。PB Sync 将选中随附扩展的清单。重启 Firefox 后需重新加载。"
                : std::wstring(L"确认要同步的浏览器配置，开启开发者模式，点击「") + loadLabel + L"」。PB Sync 将自动选择随附扩展。";
            buttons(start);
            break;
        case Page::load:
            heading = L"第 2 步 · 在 " + name + L" 加载书签扩展";
            body = std::wstring(L"1. 在地址栏打开 ") + target.managementPage + L"。\n";
            body += firefox ? L"2. 点击「临时加载附加组件」。PB Sync 将自动选择 manifest.json。\n3. 若选择框仍打开，复制下方路径，粘贴到「文件名」并点「打开」。\n\n"
                : std::wstring(L"2. 开启开发者模式，点「") + loadLabel + L"」。PB Sync 将自动选择目录。\n3. 若选择框仍打开，复制下方路径，粘贴到「文件夹」框并点「选择文件夹」。\n\n";
            body += selection.native();
            config.pszFooter = L"安装后会自动配对并同步。";
            buttons(load);
            break;
        case Page::wait:
            heading = L"第 3 步 · 等待 " + name + L" 连接";
            body = L"请保持收藏夹解锁。PB Sync 将等待扩展保存首次合并快照并完成书签同步。\n\n";
            body += firefox ? L"已安装时会等待上次配对的 Firefox 配置同步，通常在一分钟内完成。也可以在目标配置的 PB Sync 扩展中点「立即同步」。重启过 Firefox 请回到安装步骤重新加载。"
                : L"请确认当前配置已启用扩展。可重试，或在该配置的 PB Sync 扩展中点「立即同步」。";
            buttons(wait);
            break;
        case Page::paired:
            heading = name + L" 已配对，正在同步书签";
            body = L"收到扩展的同步回执后，这里会自动显示完成。";
            buttons(wait);
            break;
        case Page::done:
            heading = L"已连接 " + name + L"，书签同步完成";
            body = L"打开 PB Sync 并解锁收藏夹即可继续同步。";
            if (firefox) body += L" 重启 Firefox 后，请重新临时加载扩展。";
            break;
        case Page::expired:
            heading = L"本次连接邀请已过期";
            body = L"点击「重新连接」获取新的十分钟邀请。已加载的扩展可以直接连接。";
            buttons(expired);
            break;
        }
        config.pszMainInstruction = heading.c_str();
        config.pszContent = body.c_str();
    }

    void display(HWND window, Page next) {
        configure(next);
        SendMessageW(window, TDM_NAVIGATE_PAGE, 0, reinterpret_cast<LPARAM>(&config));
    }

    void launch(HWND window, const wchar_t* url, Page next) {
        if (reinterpret_cast<INT_PTR>(ShellExecuteW(window, L"open", exe.c_str(), url, nullptr, SW_SHOWNORMAL)) <= 32) {
            SendMessageW(window, TDM_SET_ELEMENT_TEXT, TDE_CONTENT, reinterpret_cast<LPARAM>(L"无法打开浏览器，请确认能正常启动后再重试。"));
            return;
        }
        display(window, next);
    }

    // 手动翻页只改变提示。完成、过期及锁库关闭均来自本轮邀请的状态，其他配置的后台同步不会推进向导。
    static HRESULT CALLBACK callback(HWND window, UINT message, WPARAM action, LPARAM, LONG_PTR context) {
        auto& guide = *reinterpret_cast<Guide*>(context);
        if (message == TDN_TIMER) {
            const auto state = guide.progress();
            if (state == BrowserProgress::idle) SendMessageW(window, TDM_CLICK_BUTTON, IDCLOSE, 0);
            else if (state == BrowserProgress::synced && guide.page != Page::done) guide.display(window, Page::done);
            else if (state == BrowserProgress::expired && guide.page != Page::expired) guide.display(window, Page::expired);
            else if (state == BrowserProgress::paired && guide.page != Page::paired) guide.display(window, Page::paired);
            else if (state == BrowserProgress::waiting && guide.page == Page::load && guide.picker.select(guide.selection))
                guide.display(window, Page::wait);
        }
        if (message != TDN_BUTTON_CLICKED) return S_OK;
        switch (action) {
        case openManager: {
            // 部分 Edge 版本将外部传入的扩展管理地址打开为新标签页；同一操作提供可直接粘贴的地址。
            const bool copied = copyPublicText(window, guide.target.managementPage);
            guide.launch(window, guide.target.managementPage, Page::load);
            if (!copied)
                SendMessageW(window, TDM_SET_ELEMENT_TEXT, TDE_FOOTER, reinterpret_cast<LPARAM>(L"剪贴板正忙，可手动输入上方管理页地址。"));
            break;
        }
        case directConnect:
            if (guide.firefox) guide.resumeFirefox();
            guide.launch(window, guide.firefox ? guide.target.managementPage : guide.popup.c_str(), Page::wait);
            break;
        case copyFolder: {
            const auto feedback = copyPublicText(window, guide.selection.native())
                ? L"路径已复制，请在浏览器的选择框中粘贴。" : L"剪贴板正忙，可再次复制或输入上方完整路径。";
            SendMessageW(window, TDM_SET_ELEMENT_TEXT, TDE_FOOTER, reinterpret_cast<LPARAM>(feedback));
            break;
        }
        case selectedFolder: guide.display(window, Page::wait); break;
        case back: guide.display(window, Page::load); break;
        default: return S_OK;
        }
        return S_FALSE;
    }
};
}

// 仅打开目标浏览器的固定管理页或内置扩展页面。Firefox 使用文件清单及本配置已认证的同步回执。
inline GuideResult showBrowserInstallGuide(HWND owner, const BrowserTarget& target, const Path& exe, const Path& directory,
        const std::wstring& origin, const std::function<BrowserProgress()>& progress, const std::function<void()>& resumeFirefox) {
    const auto path = std::string_view(target.channel) == "firefox" ? directory / L"manifest.json" : directory;
    install_guide::Guide guide{owner, target, exe, path, origin + L"popup.html#connect", progress, resumeFirefox};
    guide.configure(install_guide::Page::start);
    int action{};
    if (FAILED(TaskDialogIndirect(&guide.config, &action, nullptr, nullptr))) throw Fault("无法打开浏览器安装向导。");
    return action == install_guide::renew ? GuideResult::renew : GuideResult::closed;
}
}
