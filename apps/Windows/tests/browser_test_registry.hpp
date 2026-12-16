#pragma once
// 在验收进程内隔离浏览器发现和宿主注册，不改变本机真实的 App Paths 或 NativeMessagingHosts。
#include "browser_setup.hpp"

namespace browser_tests {
// 独占临时子键，退出时先恢复当前进程的 HKCU 映射，再清理自己创建的内容。
class TestRegistry {
public:
    TestRegistry() {
        DWORD created{};
        if (RegCreateKeyExW(HKEY_CURRENT_USER, path_.c_str(), 0, nullptr, 0, KEY_ALL_ACCESS,
                            nullptr, &key, &created) != ERROR_SUCCESS)
            throw pb::Fault("无法创建测试注册表。");
        if (created != REG_CREATED_NEW_KEY) {
            RegCloseKey(key);
            throw pb::Fault("测试注册表已存在。");
        }
    }
    TestRegistry(const TestRegistry&) = delete;
    TestRegistry& operator=(const TestRegistry&) = delete;
    ~TestRegistry() {
        if (mapped_) RegOverridePredefKey(HKEY_CURRENT_USER, nullptr);
        RegDeleteTreeW(key, nullptr);
        RegCloseKey(key);
        RegDeleteKeyW(HKEY_CURRENT_USER, path_.c_str());
    }

    // 仅在需要覆盖系统查找过程的测试中映射，失败时必须停止，不能回落到真实注册表。
    void mapCurrentUser() {
        if (RegOverridePredefKey(HKEY_CURRENT_USER, key) != ERROR_SUCCESS)
            throw pb::Fault("测试注册表映射失败。");
        mapped_ = true;
    }

    // 模拟安装器将带空格的本地路径以双引号包裹后注册。
    void registerApp(const pb::BrowserTarget& target, const pb::Path& path) const {
        const auto subkey = std::wstring(L"Software\\Microsoft\\Windows\\CurrentVersion\\App Paths\\") + target.executable;
        const auto quoted = L"\"" + path.native() + L"\"";
        if (RegSetKeyValueW(key, subkey.c_str(), nullptr, REG_SZ, quoted.c_str(),
                            DWORD((quoted.size() + 1) * sizeof(wchar_t))) != ERROR_SUCCESS)
            throw pb::Fault("无法设置合成程序路径。");
    }
    HKEY key{};
private:
    bool mapped_{};
    std::wstring path_ = L"Software\\PBsync-QA-" + std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(GetTickCount64());
};
}
