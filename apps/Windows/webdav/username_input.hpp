#pragma once
// WebDAV 服务窗体的英文用户名输入框。中文输入法和剪贴板限制仅作用于这个 EDIT。
#include "window_controls.hpp"
#include <imm.h>
#include <msctf.h>
#include <wrl/client.h>
#include <algorithm>
#include <cwchar>

namespace pb::davhost {
// 仅通知宿主显示用户名旁的提示，不发送剪贴板内容。
inline constexpr UINT usernamePasteRejected = WM_APP + 43;
// 允许空文本供编辑和删除，启动服务时仍由凭据校验检查必填和 Basic 用户名中的冒号。
inline bool isEnglishUsernameText(std::wstring_view text) {
    return std::ranges::all_of(text, [](wchar_t ch) { return ch >= L' ' && ch <= L'~'; });
}

class UsernameInput {
public:
    void attach(HWND edit) {
        if (!SetWindowSubclass(edit, procedure, 1, reinterpret_cast<DWORD_PTR>(this)))
            throw Fault("无法初始化用户名输入框。");
        // 解除旧式 IME 的关联。TSF 输入法独立取键，为此框关联一个没有编辑上下文的文档。
        ImmAssociateContext(edit, nullptr);
        TfClientId client{};
        activated_ = SUCCEEDED(CoCreateInstance(CLSID_TF_ThreadMgr, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&manager_))) &&
                     SUCCEEDED(manager_->Activate(&client));
        if (activated_ && SUCCEEDED(manager_->CreateDocumentMgr(&empty_))) {
            associated_ = SUCCEEDED(manager_->AssociateFocus(edit, empty_.Get(), &previous_));
        }
    }
private:
    Microsoft::WRL::ComPtr<ITfThreadMgr> manager_;
    Microsoft::WRL::ComPtr<ITfDocumentMgr> empty_, previous_;
    bool activated_{}, associated_{};

    // 在所属子窗销毁时撤销关联并平衡 Activate，其他控件由 Windows 自己恢复输入焦点。
    void detach(HWND edit) {
        if (associated_) {
            Microsoft::WRL::ComPtr<ITfDocumentMgr> removed;
            manager_->AssociateFocus(edit, previous_.Get(), &removed);
        }
        previous_.Reset();
        empty_.Reset();
        if (activated_) manager_->Deactivate();
        manager_.Reset();
    }
    // 在一次剪贴板锁定期间检查并插入同一份纯文本。混合内容整段拒绝，保留原文本和选区。
    static void paste(HWND edit) {
        if (!IsWindowEnabled(edit) || !OpenClipboard(edit)) return;
        HANDLE data = GetClipboardData(CF_UNICODETEXT);
        bool rejected = false;
        if (data) {
            if (auto text = static_cast<const wchar_t*>(GlobalLock(data))) {
                const auto end = std::wmemchr(text, L'\0', GlobalSize(data) / sizeof(wchar_t));
                rejected = !end || !isEnglishUsernameText({text, static_cast<size_t>(end - text)});
                if (!rejected && end != text) SendMessageW(edit, EM_REPLACESEL, TRUE, reinterpret_cast<LPARAM>(text));
                GlobalUnlock(data);
            }
        }
        CloseClipboard();
        if (rejected) SendMessageW(GetParent(edit), usernamePasteRejected, 0, 0);
    }
    static LRESULT CALLBACK procedure(HWND edit, UINT message, WPARAM w, LPARAM l, UINT_PTR id, DWORD_PTR data) {
        auto& input = *reinterpret_cast<UsernameInput*>(data);
        switch (message) {
        case WM_SETFOCUS: {
            const auto result = DefSubclassProc(edit, message, w, l);
            if (input.empty_) input.manager_->SetFocus(input.empty_.Get());
            return result;
        }
        case WM_IME_STARTCOMPOSITION:
        case WM_IME_COMPOSITION:
        case WM_IME_CHAR:
            return 0;
        case WM_PASTE:
            paste(edit);
            return 0;
        case WM_CHAR:
            if (w == 22) { paste(edit); return 0; } // Ctrl+V 也经过同一条校验路径。
            if (w >= 0x7f) return 0;
            break;
        case WM_UNICHAR:
            if (w == UNICODE_NOCHAR) return TRUE;
            if (w >= 0x20 && w <= 0x7e) return SendMessageW(edit, WM_CHAR, w, l);
            return 0;
        case EM_REPLACESEL:
        case WM_SETTEXT:
            if (l && !isEnglishUsernameText(reinterpret_cast<LPCWSTR>(l))) return FALSE;
            break;
        case WM_NCDESTROY:
            input.detach(edit);
            RemoveWindowSubclass(edit, procedure, id);
            break;
        }
        return DefSubclassProc(edit, message, w, l);
    }
};
}
