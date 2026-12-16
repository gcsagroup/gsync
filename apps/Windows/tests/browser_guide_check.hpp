#pragma once
// 在真实模态消息循环中验证三种浏览器的分步操作。合成回执仅用于此进程，不注册宿主或启动浏览器。
#include "browser_install_guide.hpp"
#include <stdexcept>

namespace pb::test {
inline void checkBrowserGuide() {
    using namespace install_guide;
    HWND owner = CreateWindowW(L"STATIC",L"Guide test",WS_POPUP,40,40,800,600,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
    if (!owner) throw std::runtime_error("guide test window");
    struct Owner { HWND window; ~Owner() { DestroyWindow(window); } } cleanup{owner};
    const Path directory = L"C:\\PB Sync Test\\extension";
    for (const char* channel : {"edge","chrome","firefox"}) {
        const bool firefox = std::string_view(channel) == "firefox";
        const bool edge = std::string_view(channel) == "edge";
        const BrowserTarget target{channel,firefox ? L"Firefox" : edge ? L"Edge" : L"Chrome",
                                   L"",L"",L"",firefox ? L"about:debugging#/runtime/this-firefox" :
                                   edge ? L"edge://extensions/" : L"chrome://extensions/",0};
        int tick = 0;
        bool direct = false;
        const auto result = showBrowserInstallGuide(owner,target,{},directory,[&]() {
            HWND dialog = GetLastActivePopup(owner);
            const auto text = [&](int id) { return ui::textOf(GetDlgItem(dialog,id)); };
            if (IsWindowEnabled(owner) || dialog == owner) throw std::runtime_error("modal guide ownership");
            switch (tick++) {
            case 0: {
                // 向导没有硬裁剪像素区域。支持系统圆角的桌面应读回普通窗口圆角偏好。
                HRGN region = CreateRectRgn(0,0,0,0);
                const bool compositorOwnsShape = region && GetWindowRgn(dialog,region)==ERROR;
                if (region) DeleteObject(region);
                DWM_WINDOW_CORNER_PREFERENCE corners{};
                const auto hr = DwmGetWindowAttribute(dialog,DWMWA_WINDOW_CORNER_PREFERENCE,&corners,sizeof(corners));
                if (!compositorOwnsShape || (hr != E_INVALIDARG && (FAILED(hr) || corners!=DWMWCP_ROUND)))
                    throw std::runtime_error("browser guide window corners");
                if (text(GuideView::stepLabel) != L"步骤 1 / 3" || text(GuideView::pathField) != target.managementPage ||
                    text(GuideView::secondButton) != L"已安装，直接连接") throw std::runtime_error("guide start");
                // 不提供可启动的程序。直连应留在向导，根据有无历史配置给出不同的操作说明。
                SendDlgItemMessageW(dialog,GuideView::secondButton,BM_CLICK,0,0);
                const auto hint = text(GuideView::bodyLabel);
                if (!direct || text(IDOK) != L"打开 " + std::wstring(target.name) ||
                    hint.find(L"同步收藏夹") == std::wstring::npos || (hint.find(L"自动同步") != std::wstring::npos) != edge)
                    throw std::runtime_error("direct connection must wait in place");
                return BrowserProgress::paired;
            }
            case 1:
                if (text(GuideView::headingLabel) != L"已配对，正在同步书签") throw std::runtime_error("pair receipt");
                SendDlgItemMessageW(dialog,GuideView::secondButton,BM_CLICK,0,0);
                if (direct || text(GuideView::pathField) != (firefox ? directory / L"manifest.json" : directory).native() ||
                    text(GuideView::stepLabel) != L"步骤 2 / 3") throw std::runtime_error("browser-specific installation path");
                SendDlgItemMessageW(dialog,IDOK,BM_CLICK,0,0);
                if (text(GuideView::stepLabel) != L"步骤 3 / 3" || text(GuideView::headingLabel).find(L"等待") != 0)
                    throw std::runtime_error("manual selection waits for sync");
                return BrowserProgress::synced;
            case 2:
                if (text(IDOK) != L"完成" || text(GuideView::headingLabel).find(L"书签同步完成") == std::wstring::npos)
                    throw std::runtime_error("sync receipt required");
                PostMessageW(dialog,WM_COMMAND,IDOK,0);
                return BrowserProgress::synced;
            default: throw std::runtime_error("guide did not finish");
            }
        },[&](bool enabled) { direct = enabled; return enabled && edge; });
        if (result != GuideResult::closed || tick != 3 || !IsWindowEnabled(owner)) throw std::runtime_error("guide close");
    }
    const BrowserTarget target{"edge",L"Edge",L"",L"",L"",L"test-management-page",0};
    bool expired = false;
    const auto result = showBrowserInstallGuide(owner,target,{},directory,[&]() {
        if (expired) {
            HWND dialog = GetLastActivePopup(owner);
            if (ui::textOf(GetDlgItem(dialog,IDOK)) != L"重新连接") throw std::runtime_error("expired invitation");
            PostMessageW(dialog,WM_COMMAND,IDOK,0);
        }
        expired = true;
        return BrowserProgress::expired;
    },[](bool) { return false; });
    if (result != GuideResult::renew || showBrowserInstallGuide(owner,target,{},directory,
        [] { return BrowserProgress::idle; },[](bool) { return false; }) != GuideResult::closed || !IsWindowEnabled(owner))
        throw std::runtime_error("renew or lock cancellation");
}
}
