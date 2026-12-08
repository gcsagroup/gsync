#pragma once
// Edge 本地扩展安装向导。系统对话框继续派发宿主消息，允许扩展在向导打开时配对并回报同步结果。
#include "browser_setup.hpp"
#include "edge_extension_picker.hpp"
#include <commctrl.h>
#include <shellapi.h>
#include <functional>
#include <cstring>

namespace pb {
enum class EdgeGuideResult { closed, renew };

namespace edge_guide {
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
    const Path& exe;
    const Path& directory;
    std::wstring popup;
    const std::function<BrowserProgress()>& progress;
    ExtensionPicker picker{exe};
    Page page = Page::start;
    std::wstring body{};
    TASKDIALOGCONFIG config{};

    void configure(Page next) {
        static constexpr TASKDIALOG_BUTTON start[]{{openManager, L"复制地址并打开 Edge"}, {directConnect, L"已安装，直接连接"}};
        static constexpr TASKDIALOG_BUTTON load[]{{copyFolder, L"复制扩展目录"}, {selectedFolder, L"已选择文件夹"}, {openManager, L"重新复制扩展页地址"}};
        static constexpr TASKDIALOG_BUTTON wait[]{{directConnect, L"打开扩展并重试"}, {back, L"查看安装步骤"}};
        static constexpr TASKDIALOG_BUTTON expired[]{{renew, L"重新连接"}};
        page = next;
        config = {};
        config.cbSize = sizeof(config);
        config.hwndParent = owner;
        config.dwFlags = TDF_ALLOW_DIALOG_CANCELLATION | TDF_CALLBACK_TIMER | TDF_POSITION_RELATIVE_TO_WINDOW | TDF_SIZE_TO_CONTENT;
        config.dwCommonButtons = TDCBF_CLOSE_BUTTON;
        config.pszWindowTitle = L"连接 Edge 收藏夹";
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
            config.pszMainInstruction = L"第 1 步 · 打开 Edge 的开发人员模式";
            body = L"点击下方按钮打开 Edge。如果看到新标签页，在地址栏粘贴刚复制的 edge://extensions/ 并回车。\n\n确认当前配置，开启「开发人员模式」，点击「加载解压缩的扩展」。PBsync 会在 Edge 的选择框中自动选择并安装随附扩展。";
            buttons(start);
            break;
        case Page::load:
            config.pszMainInstruction = L"第 2 步 · 在 Edge 加载书签扩展";
            body = L"1. 如果 Edge 显示新标签页，在地址栏输入 edge://extensions/ 并回车。\n2. 开启「开发人员模式」，点「加载解压缩的扩展」。PBsync 将自动选中目录并确认。\n3. 若选择框仍停留在屏幕上，复制下方目录，粘贴到「文件夹」框，再点「选择文件夹」。\n\n" + directory.wstring();
            config.pszFooter = L"安装后会自动配对并同步。";
            buttons(load);
            break;
        case Page::wait:
            config.pszMainInstruction = L"第 3 步 · 等待 Edge 连接";
            body = L"请保持 PBsync 收藏夹解锁。扩展将保存合并前的书签快照，随后同步双方的收藏夹。\n\n若长时间没有响应，请确认目标配置中的扩展已启用，再点击「打开扩展并重试」。";
            buttons(wait);
            break;
        case Page::paired:
            config.pszMainInstruction = L"Edge 已配对，正在同步书签";
            body = L"收到扩展的同步回执后，这里会自动显示完成。";
            buttons(wait);
            break;
        case Page::done:
            config.pszMainInstruction = L"已连接 Edge，书签同步完成";
            body = L"此 Edge 配置已完成本次同步。之后，打开 PBsync 并解锁收藏夹即可继续同步。";
            break;
        case Page::expired:
            config.pszMainInstruction = L"本次连接邀请已过期";
            body = L"点击「重新连接」获取新的十分钟邀请。已加载的扩展可以直接连接。";
            buttons(expired);
            break;
        }
        config.pszContent = body.c_str();
    }

    void display(HWND window, Page next) {
        configure(next);
        SendMessageW(window, TDM_NAVIGATE_PAGE, 0, reinterpret_cast<LPARAM>(&config));
    }

    void launch(HWND window, const wchar_t* url, Page next) {
        if (reinterpret_cast<INT_PTR>(ShellExecuteW(window, L"open", exe.c_str(), url, nullptr, SW_SHOWNORMAL)) <= 32) {
            SendMessageW(window, TDM_SET_ELEMENT_TEXT, TDE_CONTENT, reinterpret_cast<LPARAM>(L"无法打开 Edge。请确认 Edge 能正常启动后再重试。"));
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
            else if (state == BrowserProgress::waiting && guide.page == Page::load && guide.picker.select(guide.directory))
                guide.display(window, Page::wait);
        }
        if (message != TDN_BUTTON_CLICKED) return S_OK;
        switch (action) {
        case openManager: {
            // 部分 Edge 版本将外部传入的扩展管理地址打开为新标签页；同一操作提供可直接粘贴的地址。
            const bool copied = copyPublicText(window, L"edge://extensions/");
            guide.launch(window, L"edge://extensions/", Page::load);
            if (!copied)
                SendMessageW(window, TDM_SET_ELEMENT_TEXT, TDE_FOOTER, reinterpret_cast<LPARAM>(L"剪贴板正忙，可手动输入 edge://extensions/。"));
            break;
        }
        case directConnect: guide.launch(window, guide.popup.c_str(), Page::wait); break;
        case copyFolder: {
            const auto feedback = copyPublicText(window, guide.directory.native())
                ? L"目录已复制。请在 Edge 的文件夹选择框中粘贴。" : L"剪贴板正忙。可再次复制，或在文件夹选择框输入上方完整路径。";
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

// 本机 Edge 只打开固定管理页或内置扩展的连接页；确认目录、浏览器配置和扩展权限由 Edge 处理。
inline EdgeGuideResult showEdgeInstallGuide(HWND owner, const Path& exe, const Path& directory,
        const std::wstring& origin, const std::function<BrowserProgress()>& progress) {
    edge_guide::Guide guide{owner, exe, directory, origin + L"popup.html#connect", progress};
    guide.configure(edge_guide::Page::start);
    int action{};
    if (FAILED(TaskDialogIndirect(&guide.config, &action, nullptr, nullptr))) throw Fault("无法打开 Edge 安装向导。");
    return action == edge_guide::renew ? EdgeGuideResult::renew : EdgeGuideResult::closed;
}
}
