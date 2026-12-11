#pragma once
// 通知区域图标及菜单；命令仍由同一个窗口处理，托盘不拥有服务会话。
#include <windows.h>
#include <shellapi.h>

namespace pb::davhost {
enum Command { showWindow = 401, startService, stopService, copyVault, exitApp = 406, copyDefaultAddress };
inline constexpr wchar_t copyAddressLabel[] = L"复制连接地址";
constexpr UINT trayMessage = WM_APP + 40, serverFinished = WM_APP + 41;

class Tray {
public:
    Tray();
    ~Tray();
    // Explorer 重启会丢失图标；隐藏窗口前必须确认图标确实已注册。
    bool update(HWND window, bool running, bool stopping, bool explorerRestarted = false);
    void menu(HWND window, POINT point, bool running, bool stopping) const;

private:
    HICON running_{}, stopped_{};
    NOTIFYICONDATAW data_{};
    bool added_{};
};
} // namespace pb::davhost
