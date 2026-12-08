#pragma once
// 为用户刚在 Edge 扩展管理页打开的专用目录选择框提交随附扩展。无法确认归属、语言或控件时交给用户选择。
#include "browser_setup.hpp"
#include <algorithm>
#include <vector>

namespace pb::edge_guide {
class ExtensionPicker {
public:
    // 向导开始前已经打开的选择框不属于本轮操作，之后即使用户切回它也不提交。
    explicit ExtensionPicker(const Path& exe) : exe_(exe) {
        EnumWindows([](HWND window, LPARAM context) -> BOOL {
            auto& picker = *reinterpret_cast<ExtensionPicker*>(context);
            if (picker.isPicker(window)) picker.skip_.push_back(window);
            return TRUE;
        }, reinterpret_cast<LPARAM>(this));
    }

    // 仅在刚出现的前台专用选择框中填写实际扩展目录，回读完全一致后再按其原生确认按钮。
    bool select(const Path& directory) {
        HWND dialog = GetForegroundWindow();
        if (!dialog || std::ranges::find(skip_, dialog) != skip_.end() || !isPicker(dialog)) return false;
        skip_.push_back(dialog);
        HWND edit{}, button = GetDlgItem(dialog, IDOK);
        EnumChildWindows(dialog, [](HWND child, LPARAM context) -> BOOL {
            if (GetDlgCtrlID(child) != 1152 || !hasClass(child, L"Edit") || !IsWindowVisible(child)) return TRUE;
            *reinterpret_cast<HWND*>(context) = child;
            return FALSE;
        }, reinterpret_cast<LPARAM>(&edit));
        if (!edit || !IsWindowEnabled(edit) || !button || !hasClass(button, L"Button") ||
            !IsWindowVisible(button) || !IsWindowEnabled(button)) return false;
        auto message = [](HWND window, UINT id, WPARAM w, LPARAM l, DWORD_PTR& result) {
            return SendMessageTimeoutW(window, id, w, l, SMTO_ABORTIFHUNG | SMTO_ERRORONEXIT, 400, &result);
        };
        DWORD_PTR result{};
        if (!message(edit, WM_SETTEXT, 0, reinterpret_cast<LPARAM>(directory.c_str()), result) || !result) return false;
        std::wstring value(directory.native().size() + 2, L'\0');
        if (!message(edit, WM_GETTEXT, value.size(), reinterpret_cast<LPARAM>(value.data()), result) ||
            result != directory.native().size() || directory.native() != value.c_str() || GetForegroundWindow() != dialog)
            return false;
        // 不发送全局按键或点击坐标。确认只投递给刚校验过的 Edge 原生按钮，安装结果仍由配对回执确认。
        return message(button, BM_CLICK, 0, 0, result) != 0;
    }

private:
    const Path& exe_;
    std::vector<HWND> skip_;

    static bool hasClass(HWND window, const wchar_t* expected) {
        wchar_t name[64]{};
        return GetClassNameW(window, name, 64) && _wcsicmp(name, expected) == 0;
    }
    bool isEdge(HWND window) const {
        DWORD pid{};
        GetWindowThreadProcessId(window, &pid);
        HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
        if (!process) return false;
        wchar_t path[32768];
        DWORD length = static_cast<DWORD>(std::size(path));
        bool matches = QueryFullProcessImageNameW(process, 0, path, &length) && _wcsicmp(path, exe_.c_str()) == 0;
        CloseHandle(process);
        return matches;
    }
    bool isPicker(HWND window) const {
        if (!IsWindowVisible(window) || !hasClass(window, L"#32770")) return false;
        wchar_t title[128]{};
        GetWindowTextW(window, title, static_cast<int>(std::size(title)));
        // 加载目录与打包扩展等其他文件对话框的用途不同，只匹配已知专用标题和完整的 Edge 窗口所有权链。
        std::wstring_view caption(title);
        if (caption != L"选择扩展目录。" && caption != L"选择扩展目录" &&
            caption != L"Select the extension directory." && caption != L"Select the extension directory") return false;
        HWND owner = GetWindow(window, GW_OWNER);
        return owner && hasClass(owner, L"Chrome_WidgetWin_1") && isEdge(owner) && isEdge(window);
    }
};
}
