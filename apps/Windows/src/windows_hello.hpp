#pragma once
// Windows Hello 可用性检查与桌面验证。旧版 Win32 的进程内解锁与 Qt 客户端的持久授权独立。
#include <windows.h>
#include <atomic>
#include <functional>
#include "vault.hpp"

namespace pb {
// 仅设备缺失或当前账号未配置时引导用户检查登录选项，策略限制和临时故障另行提示。
struct HelloSetupRequired : Fault { using Fault::Fault; };

// 在工作线程只读检查当前账号和桌面接口，不弹出验证窗口，也不授予解锁权限。
void checkWindowsHello(const std::atomic_bool* cancelled = nullptr);

// 只有所属窗口的系统验证明确通过才正常返回。取消、超时和系统错误均抛出 Fault。
void verifyWindowsHello(HWND window, const wchar_t* reason, const std::atomic_bool* cancelled = nullptr);

// 只保存本进程加密的密钥副本，每次打开保险库均须重新完成所属窗口的 Hello 验证。
class SessionUnlockKey {
public:
    explicit SessionUnlockKey(Bytes key);
    ~SessionUnlockKey();
    SessionUnlockKey(const SessionUnlockKey&) = delete;
    SessionUnlockKey& operator=(const SessionUnlockKey&) = delete;
    std::shared_ptr<Vault> openAfterVerification(HWND window, const Path& file, bool bookmarks,
                                                const std::atomic_bool* cancelled = nullptr) const;
    // 通过系统验证后短暂借出密钥，回调完成或抛错时清除明文。
    void withVerifiedKey(HWND window, const std::function<void(const Bytes&)>& use,
                         const std::atomic_bool* cancelled = nullptr) const;

private:
    Bytes protectedKey;
};
}
