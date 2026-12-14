#pragma once
// Windows 客户端发起的浏览器连接。每个目标独立安装、授权、计时；所有状态仅由 UI 线程访问。
#include "vault.hpp"
#include <windows.h>
#include <array>

namespace pb {
// 每个受支持的浏览器固定一个程序、注册表宿主命名空间和内嵌扩展资源。
struct BrowserTarget {
    const char* channel;
    const wchar_t* name;
    const wchar_t* executable;
    const wchar_t* programPath;
    const wchar_t* registry;
    const wchar_t* managementPage;
    int resource;
};
extern const std::array<BrowserTarget, 3> browserTargets;
// 通道来自本机消息，必须先按固定列表校验，不能直接作为路径或注册表名。
size_t browserIndex(std::string_view channel);

// 一轮邀请的进度独立于历史连接；向导只以本轮领取者的首次同步回执判定完成。
enum class BrowserProgress { idle, waiting, paired, synced, expired };
// 展示层只收到受支持浏览器的程序路径、扩展目录和已验证的扩展来源。
struct BrowserInstallation { Path executable, directory; std::wstring origin; };

// 仅用于当前 Windows 用户的本机书签连接；短期邀请的权威状态属于此实例。
class BrowserSetup {
public:
    explicit BrowserSetup(Path root) : root_(std::move(root)) {}
    ~BrowserSetup();
    // 仅在用户点击目标浏览器时注册宿主并打开安装界面。安装目录稳定，浏览器升级可复用。
    void start(size_t index, HWND owner);
    // 为指定浏览器注册本机宿主并准备有时限的邀请，由调用方显示安装界面。
    BrowserInstallation begin(size_t index);
    // 关闭向导时撤销未完成的当前邀请，已同步的状态保留。
    void finish(size_t index);
    // 准备指定包和当前用户宿主并创建短期邀请，返回浏览器可以加载的目录。
    Path prepare(size_t index, HKEY userRegistry = HKEY_CURRENT_USER);
    // 只为仍在有效期的邀请返回解密材料；通道在调用前已通过固定列表校验。
    Bytes invitation(size_t index);
    // 消息认证通过后绑定本轮领取者，允许同一扩展配置在响应丢失时重试。
    void claim(size_t index, const std::string& installation);
    // Firefox 的扩展页地址按配置随机分配。用户明确选择重连后，仅接受上次成功配对的配置的认证同步回执。
    void resumeFirefox();
    // 扩展在合并与本地保存均成功后回执。其他配置的定时同步不能消费本轮邀请。
    void connected(size_t index, std::string_view installation);
    // 清除超时材料；返回值通知 UI 是否需要重绘。时间基于单调计数器。
    bool expire(ULONGLONG now = GetTickCount64());
    // 锁定收藏夹时立即撤销所有尚未完成的邀请。
    void reset();
    const std::wstring& status(size_t index) const { return slots_.at(index).status; }
    // 本次解锁以来是否已有同步回执，与新邀请的进度分开，关闭向导不会丢掉已有连接。
    bool hasSynced(size_t index) const { return slots_.at(index).hasSynced; }
    BrowserProgress progress(size_t index) const { return slots_.at(index).progress; }
private:
    struct Slot {
        Bytes key;
        ULONGLONG deadline{};
        std::string claimant;
        bool hasSynced{};
        BrowserProgress progress = BrowserProgress::idle;
        std::wstring extensionOrigin;
        std::string previousProfile;
        bool resuming{};
        std::wstring status = L"等待连接";
    };
    std::array<Slot, 3> slots_;
    Path root_;
    Path directory(size_t index) const;
    void clear(size_t index);
};
}
