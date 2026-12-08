#pragma once
// 仅为目标浏览器的扩展专用选择框提交本次安装路径。无法确认归属、语言或控件时交给用户选择。
#include "browser_setup.hpp"
#include <algorithm>
#include <vector>

namespace pb::install_guide {
class ExtensionPicker {
public:
    // 向导开始前已经打开的选择框不属于本轮操作，之后即使用户切回它也不提交。
    ExtensionPicker(const Path& exe, bool firefox) : exe_(exe), firefox_(firefox) {
        EnumWindows([](HWND window, LPARAM context) -> BOOL {
            auto& picker = *reinterpret_cast<ExtensionPicker*>(context);
            if (picker.isPicker(window)) picker.skip_.push_back(window);
            return TRUE;
        }, reinterpret_cast<LPARAM>(this));
    }

    // Chromium 选择目录，Firefox 选择 manifest.json。两者都须回读完整路径后才按原生确认按钮。
    bool select(const Path& path) {
        HWND dialog = GetForegroundWindow();
        if (!dialog || std::ranges::find(skip_, dialog) != skip_.end() || !isPicker(dialog)) return false;
        // Windows 的文件名框是 cmb13 (1148)，目录名框是 edt1 (1152)。同一选择器还可能带搜索框。
        struct Input { int id; HWND edit{}; } input{firefox_ ? 1148 : 1152};
        HWND button = GetDlgItem(dialog, IDOK);
        EnumChildWindows(dialog, [](HWND child, LPARAM context) -> BOOL {
            auto& input = *reinterpret_cast<Input*>(context);
            if (GetDlgCtrlID(child) != input.id || !hasClass(child, L"Edit") || !IsWindowVisible(child)) return TRUE;
            input.edit = child;
            return FALSE;
        }, reinterpret_cast<LPARAM>(&input));
        HWND edit = input.edit;
        if (!edit || !IsWindowEnabled(edit) || !button || !hasClass(button, L"Button") ||
            !IsWindowVisible(button) || !IsWindowEnabled(button)) return false;
        auto message = [](HWND window, UINT id, WPARAM w, LPARAM l, DWORD_PTR& result) {
            return SendMessageTimeoutW(window, id, w, l, SMTO_ABORTIFHUNG | SMTO_ERRORONEXIT, 400, &result);
        };
        DWORD_PTR result{};
        skip_.push_back(dialog);
        if (!message(edit, WM_SETTEXT, 0, reinterpret_cast<LPARAM>(path.c_str()), result) || !result) return false;
        std::wstring value(path.native().size() + 2, L'\0');
        if (!message(edit, WM_GETTEXT, value.size(), reinterpret_cast<LPARAM>(value.data()), result) ||
            result != path.native().size() || path.native() != value.c_str() || GetForegroundWindow() != dialog)
            return false;
        // 确认只投递给刚校验过的原生按钮，安装结果仍由配对回执确认。
        return message(button, BM_CLICK, 0, 0, result) != 0;
    }

private:
    const Path& exe_;
    bool firefox_;
    std::vector<HWND> skip_;

    static bool hasClass(HWND window, const wchar_t* expected) {
        wchar_t name[64]{};
        return GetClassNameW(window, name, 64) && _wcsicmp(name, expected) == 0;
    }
    bool isTargetBrowser(HWND window) const {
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
        // 普通「打开」和网页文件上传框也属于浏览器，必须额外匹配扩展安装专用标题。
        std::wstring_view caption(title);
        if (firefox_) {
            if (caption != L"请选择 manifest.json 文件或 .xpi/.zip 压缩包" &&
                caption != L"Select manifest.json file or .xpi/.zip archive") return false;
        } else if (caption != L"选择扩展目录。" && caption != L"选择扩展目录" &&
                   caption != L"选择扩展程序目录。" && caption != L"选择扩展程序目录" &&
                   caption != L"Select the extension directory." && caption != L"Select the extension directory") return false;
        HWND owner = GetWindow(window, GW_OWNER);
        return owner && hasClass(owner, firefox_ ? L"MozillaWindowClass" : L"Chrome_WidgetWin_1") &&
               isTargetBrowser(owner) && isTargetBrowser(window);
    }
};
}
