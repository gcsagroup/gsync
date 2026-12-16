#pragma once
// Windows 客户端发起的浏览器连接。每个目标独立安装、授权、计时；所有状态仅由 UI 线程访问。
#include "vault.hpp"
#include <windows.h>
#include <array>
#include <optional>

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
// 列表和启动共用本机检测，找不到可用程序时返回空路径。检测不注册宿主、不创建邀请。
Path browserExecutable(const BrowserTarget& target);

// 本轮领取者或用户选择重连的上次配置，均须通过认证同步回执才能完成向导。
enum class BrowserProgress { idle, waiting, paired, synced, expired };
// 展示层只需程序路径与扩展目录。扩展来源仅用于本机宿主白名单。
struct BrowserInstallation { Path executable, directory; };

// 仅用于当前 Windows 用户的本机书签连接；短期邀请的权威状态属于此实例。
class BrowserSetup {
public:
    explicit BrowserSetup(Path root) : root_(std::move(root)) {}
    ~BrowserSetup();
    // 仅在用户点击目标浏览器时注册宿主并打开安装界面。安装目录稳定，浏览器升级可复用。
    void start(size_t index, HWND owner);
    // 点击时重新检测安装状态。程序已卸载时不创建邀请，调用方刷新列表即可。
    std::optional<BrowserInstallation> begin(size_t index);
    // 关闭向导时撤销未完成的当前邀请，已同步的状态保留。
    void finish(size_t index);
    // 准备指定包和当前用户宿主并创建短期邀请，返回浏览器可以加载的目录。
    Path prepare(size_t index, HKEY userRegistry = HKEY_CURRENT_USER);
    // 只为仍在有效期的邀请返回解密材料；通道在调用前已通过固定列表校验。
    Bytes invitation(size_t index);
    // 消息认证通过后绑定本轮领取者，允许同一扩展配置在响应丢失时重试。
    void claim(size_t index, const std::string& installation);
    // 显式选择直连才允许上次配置的自动同步完成向导，返回是否能自动重连。切回安装时撤销此选择。
    bool setDirect(size_t index, bool direct);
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
