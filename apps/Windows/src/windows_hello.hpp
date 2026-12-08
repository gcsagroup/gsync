#pragma once
// Windows Hello 仅授权本次进程中的保险库解锁，调用方始终保留主密码入口。
#include <windows.h>
#include <atomic>
#include "vault.hpp"

namespace pb {
// 在系统验证完成后返回结果。取消、超时和设备不可用均不授权调用方解锁。
bool verifyWindowsHello(HWND window, const wchar_t* reason, const std::atomic_bool* cancelled = nullptr);

// 只保存本进程加密的密钥副本，每次打开保险库均须重新完成所属窗口的 Hello 验证。
class SessionUnlockKey {
public:
    explicit SessionUnlockKey(Bytes key);
    ~SessionUnlockKey();
    SessionUnlockKey(const SessionUnlockKey&) = delete;
    SessionUnlockKey& operator=(const SessionUnlockKey&) = delete;
    std::shared_ptr<Vault> openAfterVerification(HWND window, const Path& file, bool bookmarks,
                                                const std::atomic_bool* cancelled = nullptr) const;

private:
    Bytes protectedKey;
};
}
