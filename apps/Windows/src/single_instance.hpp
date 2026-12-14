#pragma once
// Windows 客户端和 WebDAV 分别独占各自的会话内互斥锁；锁名和窗口类不随 EXE 路径或版本改变。
#include <windows.h>

namespace pb {
// 同一产品的 Qt 和 Win32 入口共用这对名称。互斥锁限制进程数，窗口类只定位本产品的唤起接收端。
struct InstanceIdentity {
    LPCWSTR mutex;
    LPCWSTR windowClass;
};
inline constexpr InstanceIdentity clientIdentity{L"Local\\GCSA.Gsync.Client.Instance", L"GsyncMainWindow"};
inline constexpr InstanceIdentity webDavIdentity{L"Local\\GCSA.Gsync.WebDAV.Instance", L"GsyncWebDavWindow"};

// 跨进程只允许无参数的窗口唤起请求，不传递口令、路径或业务命令。
inline constexpr UINT activateInstance = WM_APP + 42;
enum class LaunchResult { primary, activated, busy, failed };

class InstanceLock {
    static void allowForeground(HWND window) {
        DWORD pid{};
        if (GetWindowThreadProcessId(window, &pid)) AllowSetForegroundWindow(pid);
    }
public:
    InstanceLock() = default;
    InstanceLock(const InstanceLock&) = delete;
    InstanceLock& operator=(const InstanceLock&) = delete;
    ~InstanceLock() {
        if (owned_) ReleaseMutex(mutex_);
        if (mutex_) CloseHandle(mutex_);
    }

    // GUI 线程启动时调用一次，并持锁至窗口及后台资源全部销毁。无窗口服务入口遇到已有实例立即返回。
    LaunchResult enter(InstanceIdentity identity, bool interactive, bool (*activateLegacy)(HWND)) {
        mutex_ = CreateMutexExW(nullptr, identity.mutex, 0, SYNCHRONIZE | MUTEX_MODIFY_STATE);
        if (!mutex_) return LaunchResult::failed;
        const auto deadline = GetTickCount64() + 5000;
        DWORD wait = WaitForSingleObject(mutex_, 0);
        for (;;) {
            if (wait == WAIT_OBJECT_0 || wait == WAIT_ABANDONED) {
                owned_ = true;
                // 升级时无锁旧版可能仍在运行，由调用方使用该窗口已有的显示方式。
                if (HWND prior = FindWindowW(identity.windowClass, nullptr)) {
                    if (!interactive) return LaunchResult::busy;
                    allowForeground(prior);
                    return activateLegacy(prior) ? LaunchResult::activated : LaunchResult::busy;
                }
                return LaunchResult::primary;
            }
            if (wait != WAIT_TIMEOUT) return LaunchResult::failed;
            if (!interactive || GetTickCount64() >= deadline) return LaunchResult::busy;
            if (HWND window = FindWindowW(identity.windowClass, nullptr)) {
                allowForeground(window);
                DWORD_PTR accepted{};
                if (SendMessageTimeoutW(window, activateInstance, 0, 0, SMTO_ABORTIFHUNG | SMTO_BLOCK | SMTO_ERRORONEXIT,
                                        300, &accepted) && accepted) return LaunchResult::activated;
            }
            // 首个窗体可能还未就绪，或正在退出。异常退出时内核交还锁，无须删除标记文件。
            wait = WaitForSingleObject(mutex_, 50);
        }
    }
private:
    HANDLE mutex_{};
    bool owned_{};
};
}
