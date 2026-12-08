#pragma once
// Windows 原生消息桥。兼容旧扩展，新配对和日常消息由不同的密钥验证。
#include <windows.h>
#include <functional>
#include "vault.hpp"

namespace pb {
constexpr UINT browserMessage = WM_APP + 2;
constexpr size_t browserResponseLimit = 1024 * 1024;

class BrowserBridge {
public:
    // 通道在密钥查找前校验；解密后的请求才允许触发领取授权或书签操作。
    using KeyProvider = std::function<Bytes(std::string_view, bool)>;
    using RequestHandler = std::function<Json(std::string_view, bool, const Json&)>;
    BrowserBridge(HWND app, const Path& profile);
    ~BrowserBridge();
    BrowserBridge(const BrowserBridge&) = delete;
    BrowserBridge& operator=(const BrowserBridge&) = delete;

    void receive(const KeyProvider& pairingKey, const RequestHandler& action);
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

// 浏览器用同一个 EXE 启动本机消息宿主，参数由浏览器提供。
bool isBrowserHost();
int runBrowserHost(const Path& profile);
}
