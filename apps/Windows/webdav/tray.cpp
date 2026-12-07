// 绿色播放、灰色停止同时用形状与颜色表达状态，无需外部图片文件。
#include "tray.hpp"
#include "window_controls.hpp"
#include <array>
#include <cmath>
#include <cstdint>

namespace pb::davhost {
namespace {
HICON statusIcon(bool running) {
    constexpr int size = 32;
    BITMAPINFO info{};
    info.bmiHeader = {sizeof(BITMAPINFOHEADER), size, -size, 1, 32, BI_RGB, 0, 0, 0, 0, 0};
    void* pixels{};
    HBITMAP color = CreateDIBSection(nullptr, &info, DIB_RGB_COLORS, &pixels, nullptr, 0);
    std::array<BYTE, size * size / 8> empty{};
    HBITMAP mask = CreateBitmap(size, size, 1, 1, empty.data());
    HICON result{};
    if (color && mask) {
        auto bg = running ? ui::green : ui::secondary;
        for (int y = 0; y < size; ++y)
            for (int x = 0; x < size; ++x) {
                // 小尺寸托盘也保留清晰的透明边沿，ARGB 使用系统图标要求的预乘格式。
                unsigned a = 0, r = 0, g = 0, b = 0;
                for (int i = 0; i < 4; ++i)
                    for (int j = 0; j < 4; ++j) {
                        double sx = x + (i + .5) / 4, sy = y + (j + .5) / 4;
                        if ((sx - 16) * (sx - 16) + (sy - 16) * (sy - 16) > 225) continue;
                        bool mark = running ? sx >= 11 && std::abs(sy - 16) < (24 - sx) * .66
                                            : sx >= 10 && sx < 22 && sy >= 10 && sy < 22;
                        a += 255;
                        r += mark ? 255 : GetRValue(bg);
                        g += mark ? 255 : GetGValue(bg);
                        b += mark ? 255 : GetBValue(bg);
                    }
                static_cast<uint32_t*>(pixels)[y * size + x] =
                    (a / 16 << 24) | (r / 16 << 16) | (g / 16 << 8) | (b / 16);
            }
        ICONINFO icon{TRUE, 0, 0, mask, color};
        result = CreateIconIndirect(&icon);
    }
    if (color) DeleteObject(color);
    if (mask) DeleteObject(mask);
    return result;
}
} // namespace
Tray::Tray() : running_(statusIcon(true)), stopped_(statusIcon(false)) {}
Tray::~Tray() {
    if (added_) Shell_NotifyIconW(NIM_DELETE, &data_);
    if (running_) DestroyIcon(running_);
    if (stopped_) DestroyIcon(stopped_);
}
bool Tray::update(HWND window, bool running, bool stopping, bool explorerRestarted) {
    if (explorerRestarted) added_ = false;
    data_.cbSize = sizeof(data_);
    data_.hWnd = window;
    data_.uID = 1;
    data_.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP | NIF_SHOWTIP;
    data_.uCallbackMessage = trayMessage;
    data_.hIcon = running ? running_ : stopped_;
    if (!data_.hIcon) return false;
    // 任务切换器的小图标与通知区域使用同一个句柄，主窗口品牌仍使用类图标。
    if (reinterpret_cast<HICON>(SendMessageW(window, WM_GETICON, ICON_SMALL, 0)) != data_.hIcon)
        SendMessageW(window, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(data_.hIcon));
    wcscpy_s(data_.szTip, stopping  ? L"PBsync WebDAV · 正在停止"
                          : running ? L"PBsync WebDAV · 运行中"
                                    : L"PBsync WebDAV · 已停止");
    if (added_ && Shell_NotifyIconW(NIM_MODIFY, &data_)) return true;
    added_ = Shell_NotifyIconW(NIM_ADD, &data_) != FALSE;
    // 延迟或重复的 TaskbarCreated 广播可能到达已恢复的图标，复用其注册。
    if (!added_ && explorerRestarted) added_ = Shell_NotifyIconW(NIM_MODIFY, &data_) != FALSE;
    if (added_) {
        data_.uVersion = NOTIFYICON_VERSION_4;
        Shell_NotifyIconW(NIM_SETVERSION, &data_);
    }
    return added_;
}
void Tray::menu(HWND window, POINT point, bool running, bool stopping) const {
    HMENU menu = CreatePopupMenu();
    if (!menu) return;
    AppendMenuW(menu, MF_STRING, showWindow, L"打开窗口");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING | (running ? MF_GRAYED : 0), startService, L"启动服务");
    AppendMenuW(menu, MF_STRING | (!running || stopping ? MF_GRAYED : 0), stopService, L"停止服务");
    const UINT copy = MF_STRING | (running && !stopping ? 0 : MF_GRAYED);
    AppendMenuW(menu, copy, copyBookmarks, L"复制收藏夹地址");
    AppendMenuW(menu, copy, copyVault, L"复制密码库地址");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, exitApp, L"退出程序");
    SetMenuDefaultItem(menu, showWindow, FALSE);
    if (point.x == -1 && point.y == -1) GetCursorPos(&point);
    SetForegroundWindow(window);
    int cmd =
        TrackPopupMenuEx(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON | TPM_NONOTIFY, point.x, point.y, window, nullptr);
    DestroyMenu(menu);
    PostMessageW(window, cmd ? WM_COMMAND : WM_NULL, cmd, 0);
}
} // namespace pb::davhost
