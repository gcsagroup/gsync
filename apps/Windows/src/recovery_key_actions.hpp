#pragma once
// 恢复密钥的显式导出操作。剪贴板和文件只包含界面所示的 Base64 文本。
#include "vault.hpp"
#include <windows.h>
#include <commdlg.h>
#include <cstring>

namespace pb::ui {
// 发布前先标记剪贴板内容禁止进入 Windows 历史或设备同步。系统仅在成功时接管内存。
inline bool copyRecoveryKey(HWND owner, const std::wstring& key) {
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
        publish(CF_UNICODETEXT, key.c_str(), (key.size() + 1) * sizeof(wchar_t));
    CloseClipboard();
    return copied;
}

// 选择器内部也会派发锁屏消息，返回时须再次确认表单仍有效，然后才编码和写盘。
inline const wchar_t* saveRecoveryKey(HWND owner, const std::wstring& key, const bool& closed) {
    wchar_t filename[32768] = L"PB Sync 恢复密钥.txt";
    OPENFILENAMEW dialog{};
    dialog.lStructSize = sizeof(dialog);
    dialog.hwndOwner = owner;
    dialog.lpstrTitle = L"保存恢复密钥";
    dialog.lpstrFile = filename;
    dialog.nMaxFile = static_cast<DWORD>(std::size(filename));
    dialog.lpstrFilter = L"文本文档 (*.txt)\0*.txt\0";
    dialog.lpstrDefExt = L"txt";
    dialog.Flags = OFN_PATHMUSTEXIST | OFN_OVERWRITEPROMPT | OFN_NOCHANGEDIR | OFN_DONTADDTORECENT;
    if (!GetSaveFileNameW(&dialog)) return CommDlgExtendedError() ? L"无法打开文件选择器" : nullptr;
    if (closed) return nullptr;
    const Path path(filename);
    if (_wcsicmp(path.extension().c_str(), L".txt") != 0) return L"请选择 .txt 文件";
    // 已展示的 Base64 字符均是 ASCII，和 UTF-8 字节逐一对应，不添加 BOM 或换行。
    Bytes text(key.begin(), key.end());
    struct Wipe { Bytes& data; ~Wipe() { SecureZeroMemory(data.data(), data.size()); } } wipe{text};
    writeAtomic(path, text);
    return L"文件已保存";
}
}
