#pragma once
// Windows 恢复材料的显式导出。剪贴板只含原始密钥，明文 TXT 同时标明它对应的保险库。
#include "vault.hpp"
#include "private_clipboard.hpp"
#include <windows.h>
#include <commdlg.h>
#include <cwchar>
#include <optional>

namespace pb::ui {
// 来源是打开面板时的快照。WebDAV 位置来自已验证的连接地址，服务器凭据不进入导出接口。
struct RecoveryKeySource {
    std::wstring name, location;
    bool remote;
};

// 复用保险库的 Base64 编码。宽字符串交给面板独占，转码期间的原始字节和窄字符串在异常时也擦除。
inline std::wstring recoveryKeyText(Bytes key) {
    std::string encoded;
    struct Wipe {
        Bytes& key;
        std::string& encoded;
        ~Wipe() {
            SecureZeroMemory(key.data(), key.size());
            SecureZeroMemory(encoded.data(), encoded.size());
        }
    } wipe{key, encoded};
    encoded = base64(key);
    return wide(encoded);
}

// 按 UTF-8 写出一份可独立阅读的恢复说明。密钥单独占一行，写入或抛错后均擦除明文缓冲。
inline void writeRecoveryDocument(const Path& path, const RecoveryKeySource& source, const std::wstring& key) {
    SYSTEMTIME now{};
    GetSystemTime(&now);
    wchar_t stamp[32]{};
    std::swprintf(stamp, std::size(stamp), L"%04u-%02u-%02uT%02u:%02u:%02uZ",
                  now.wYear, now.wMonth, now.wDay, now.wHour, now.wMinute, now.wSecond);
    // 库名和位置均按单行显示，元数据中的控制字符不能在说明中插入伪造字段。
    auto singleLine = [](std::wstring value) {
        for (auto& ch : value) if (ch < L' ') ch = L' ';
        return value;
    };
    // 旧远程库可能沿用系统默认名称。仅在导出说明中转换，保留用户命名和已有清单。
    const auto name = source.remote && source.name == L"WebDAV 保险库" ? L"远程保险库" : singleLine(source.name);
    const auto heading = utf8(L"Gsync 保险库恢复信息\r\n\r\n保险库名称：" + name +
        (source.remote ? L"\r\n服务器地址：" : L"\r\n保险库文件位置：") + singleLine(source.location) +
        L"\r\n导出时间（UTC）：" + stamp + L"\r\n\r\n恢复密钥\r\n");
    const std::string_view instructions = source.remote
        ? "\r\n\r\n使用方法：在 Gsync 中选择「连接服务器」，输入上述地址、用户名和密码，再将上方完整密钥粘贴到保险库解锁框。"
        : "\r\n\r\n使用方法：在 Gsync 中打开上述保险库文件，将上方完整密钥粘贴到解锁框。";
    constexpr std::string_view warning = "\r\n请勿分享此明文文件，请将它与保险库分开保管。\r\n";
    Bytes text;
    text.reserve(heading.size() + key.size() + instructions.size() + warning.size());
    struct Wipe { Bytes& data; ~Wipe() { SecureZeroMemory(data.data(), data.size()); } } wipe{text};
    text.insert(text.end(), heading.begin(), heading.end());
    text.insert(text.end(), key.begin(), key.end()); // Base64 字符的 UTF-8 编码与 ASCII 相同。
    text.insert(text.end(), instructions.begin(), instructions.end());
    text.insert(text.end(), warning.begin(), warning.end());
    writeAtomic(path, text);
}

// 已完成的文件操作携带反馈。取消或锁屏返回空结果，面板保留原状态。
struct RecoveryFileResult {
    const wchar_t* message;
    bool saved;
};

// 选择器内部也会派发锁屏消息，返回时须再次确认表单仍有效，然后才编码和写盘。
inline std::optional<RecoveryFileResult> saveRecoveryKey(HWND owner, const RecoveryKeySource& source,
                                                         const std::wstring& key, const bool& closed) {
    wchar_t filename[32768] = L"Gsync 恢复密钥.txt";
    OPENFILENAMEW dialog{};
    dialog.lStructSize = sizeof(dialog);
    dialog.hwndOwner = owner;
    dialog.lpstrTitle = L"保存恢复密钥";
    dialog.lpstrFile = filename;
    dialog.nMaxFile = static_cast<DWORD>(std::size(filename));
    dialog.lpstrFilter = L"文本文档 (*.txt)\0*.txt\0";
    dialog.lpstrDefExt = L"txt";
    dialog.Flags = OFN_PATHMUSTEXIST | OFN_OVERWRITEPROMPT | OFN_NOCHANGEDIR | OFN_DONTADDTORECENT;
    if (!GetSaveFileNameW(&dialog)) {
        if (CommDlgExtendedError()) return RecoveryFileResult{L"无法打开文件选择器", false};
        return {};
    }
    if (closed) return {};
    const Path path(filename);
    if (_wcsicmp(path.extension().c_str(), L".txt") != 0) return RecoveryFileResult{L"请选择 .txt 文件", false};
    // 用户可以打开曾被改名为 .txt 的保险库，选址时仍须保护正在使用的原文件。
    if (!source.remote && std::filesystem::exists(path) && std::filesystem::equivalent(path, source.location))
        return RecoveryFileResult{L"请选择其他文件，避免覆盖保险库", false};
    writeRecoveryDocument(path, source, key);
    return RecoveryFileResult{L"文件已保存", true};
}
}
