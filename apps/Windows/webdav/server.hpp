#pragma once
// 原生 HTTP.sys 会话；图形窗体和旧脚本的兼容入口调用同一服务，不启动解释器。
#include "vault.hpp"
#include <winsock2.h>
#include <windows.h>
#include <http.h>
#include <atomic>
#include <functional>
#include <thread>

namespace pb::davhost {
enum class Mode { local, https, privateHttp };

// 参数错误带有对应的设置项，窗体可就地提示；无窗口入口仍按普通启动失败处理。
enum class Setting { address, port, directory, username, password };
struct SettingError : Fault {
    Setting setting;
    SettingError(Setting field, const char* message) : Fault(message), setting(field) {}
};

// 窗体只列出本机可用的 IPv4 地址，局域网 HTTP 仅接受私网网卡地址。
std::vector<std::wstring> addresses(Mode mode);
// 只接受对应模式允许的本机地址和端口，历史脚本可以显式申请兼容的通配前缀。
std::wstring endpoint(Mode mode, const std::wstring& address, unsigned port, bool legacyWildcard = false);
// 按 UTF-8 编码本次会话的 Basic 凭据，返回值只用于内存中的请求验证。
std::string authorization(const std::wstring& user, const std::wstring& password);
// 返回 Basic 用户名需要修正的原因，空指针表示可以使用。
const char* usernameIssue(std::wstring_view user);
// 启动旧测试脚本需要的无窗体模式；父进程关闭匿名管道表示结束该服务。
int runFixture();

// 成功构造表示前缀已注册。requestStop 可由 UI 线程调用，销毁时等待后台释放所有请求。
class Server {
public:
    Server(std::wstring prefix, Path root, std::string auth, std::function<void(ULONG)> finished);
    ~Server();
    Server(const Server&) = delete;
    Server& operator=(const Server&) = delete;
    void requestStop();

private:
    Path root_;
    std::string auth_;
    HTTP_SERVER_SESSION_ID session_{};
    HTTP_URL_GROUP_ID group_{};
    HANDLE queue_{};
    std::vector<HANDLE> directories_;
    bool initialized_{};
    std::atomic_bool stopping_{};
    std::atomic<HTTP_REQUEST_ID> active_{};
    std::thread worker_;
    ULONG receive();
    void release();
};

// 请求头已由 HTTP.sys 解析。统一保险库和旧端点各自限制对象名称，响应不记录原始认证头。
void serveRequest(HANDLE queue, const HTTP_REQUEST& request, const Path& root, std::string_view auth);
} // namespace pb::davhost
