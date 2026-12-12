#pragma once
// 保险库字段与恢复密钥共用的 Windows 私有剪贴板写入。
#include <windows.h>
#include <cstring>
#include <string>

namespace pb::ui {
// 发布前先标记剪贴板内容禁止进入 Windows 历史或设备同步。系统仅在成功时接管内存。
inline bool copyPrivateText(HWND owner, const std::wstring& text) {
    const auto exclude = RegisterClipboardFormatW(L"ExcludeClipboardContentFromMonitorProcessing");
    if (!exclude || !OpenClipboard(owner)) return false;
    auto publish = [](UINT format, const void* data, size_t length) {
        HGLOBAL block = GlobalAlloc(GMEM_MOVEABLE, length);
        if (!block) return false;
        if (void* out = GlobalLock(block)) {
            std::memcpy(out, data, length);
            GlobalUnlock(block);
            if (SetClipboardData(format, block)) return true;
            if (void* discarded = GlobalLock(block)) {
                SecureZeroMemory(discarded, length);
                GlobalUnlock(block);
            }
        }
        GlobalFree(block);
        return false;
    };
    const DWORD enabled = 1;
    bool copied = EmptyClipboard() && publish(exclude, &enabled, sizeof(enabled)) &&
        publish(CF_UNICODETEXT, text.c_str(), (text.size() + 1) * sizeof(wchar_t));
    CloseClipboard();
    return copied;
}
}
