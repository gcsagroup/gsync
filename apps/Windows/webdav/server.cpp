// Windows HTTP Server API v2 的监听、取消和释放。TLS 和 URL 预留沿用系统 HTTP.sys 配置。
#include "server.hpp"
#include "listen_addresses.hpp"
#include <iphlpapi.h>
#include <netioapi.h>
#include <ws2tcpip.h>
#include <algorithm>
#include <optional>

namespace pb::davhost {
namespace {
void check(ULONG code) {
    if (code == NO_ERROR) return;
    if (code == ERROR_ACCESS_DENIED) throw Fault("无法监听，请检查此地址的 HTTP.sys URL 预留权限。");
    if (code == ERROR_ALREADY_EXISTS || code == ERROR_SHARING_VIOLATION)
        throw Fault("监听地址或端口已被其他服务占用。");
    throw Fault("HTTP.sys 初始化失败，系统错误码 " + std::to_string(code));
}
InterfaceKind interfaceKind(const IP_ADAPTER_ADDRESSES& adapter) {
    MIB_IF_ROW2 row{};
    row.InterfaceLuid = adapter.Luid;
    // 虚拟网卡也常报告为 Ethernet，直接看名称会受语言和重命名影响。
    if (GetIfEntry2(&row) == NO_ERROR && !row.InterfaceAndOperStatusFlags.HardwareInterface) return InterfaceKind::other;
    if (adapter.IfType == IF_TYPE_IEEE80211 || row.PhysicalMediumType == NdisPhysicalMediumNative802_11 ||
        row.PhysicalMediumType == NdisPhysicalMediumWirelessLan) return InterfaceKind::wifi;
    if (adapter.IfType == IF_TYPE_ETHERNET_CSMACD || adapter.IfType == IF_TYPE_FASTETHER ||
        adapter.IfType == IF_TYPE_FASTETHER_FX || adapter.IfType == IF_TYPE_GIGABITETHERNET ||
        row.PhysicalMediumType == NdisPhysicalMedium802_3) return InterfaceKind::ethernet;
    return InterfaceKind::other;
}
} // namespace

std::vector<std::wstring> addresses(Mode mode) {
    if (mode == Mode::local) return {L"127.0.0.1"};
    std::vector<BYTE> bytes(16384);
    ULONG size = static_cast<ULONG>(bytes.size()), rc;
    // 网卡在查询期间反复上下线时，避免界面线程无限重试或反复申请相同大小的缓冲区。
    for (int attempt = 0; ; ++attempt) {
        rc = GetAdaptersAddresses(AF_INET,
                                  GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER,
                                  nullptr, reinterpret_cast<IP_ADAPTER_ADDRESSES*>(bytes.data()), &size);
        if (rc != ERROR_BUFFER_OVERFLOW) break;
        if (size <= bytes.size() || attempt == 3) throw Fault("本机网卡信息已变化，请重试。");
        bytes.resize(size);
    }
    std::vector<ListenAddress> result;
    if (rc == ERROR_NO_DATA) return orderedAddresses({}, mode == Mode::https);
    if (rc != NO_ERROR) throw Fault("读取本机网卡失败。");
    for (auto a = reinterpret_cast<IP_ADAPTER_ADDRESSES*>(bytes.data()); a; a = a->Next) {
        if (a->OperStatus != IfOperStatusUp || a->IfType == IF_TYPE_SOFTWARE_LOOPBACK) continue;
        std::optional<InterfaceKind> kind;
        for (auto u = a->FirstUnicastAddress; u; u = u->Next) {
            if (u->DadState != IpDadStatePreferred && u->DadState != IpDadStateDeprecated) continue;
            const auto& socket = u->Address;
            if (!socket.lpSockaddr || socket.iSockaddrLength < static_cast<int>(sizeof(sockaddr_in)) ||
                socket.lpSockaddr->sa_family != AF_INET) continue;
            const auto& ip = reinterpret_cast<const sockaddr_in*>(socket.lpSockaddr)->sin_addr;
            const auto& b = ip.S_un.S_un_b;
            if (!eligibleIPv4(b.s_b1, b.s_b2, mode == Mode::privateHttp)) continue;
            // 仅对至少有一个可用地址的接口查询系统硬件属性，同一网卡的多个地址共享结果。
            if (!kind) kind = interfaceKind(*a);
            wchar_t text[INET_ADDRSTRLEN]{};
            if (InetNtopW(AF_INET, &ip, text, INET_ADDRSTRLEN)) result.push_back({*kind, a->Ipv4Metric, text});
        }
    }
    return orderedAddresses(std::move(result), mode == Mode::https);
}

std::vector<std::wstring> listenOptions(bool https) {
    auto result = addresses(https ? Mode::https : Mode::privateHttp);
    if (!https) result.emplace_back(L"127.0.0.1");
    return result;
}

std::wstring endpoint(Mode mode, const std::wstring& address, unsigned port, bool legacyWildcard) {
    if (!port || port > 65535) throw SettingError(Setting::port, "1–65535");
    // 通配地址仅用于旧脚本显式选择的虚拟机入口；窗体始终绑定指定网卡。
    if (!(legacyWildcard && mode != Mode::local && address == L"+")) {
        auto available = addresses(mode);
        if (std::ranges::find(available, address) == available.end())
            throw SettingError(Setting::address, "请重新选择可用地址");
    }
    return (mode == Mode::https ? L"https://" : L"http://") + address + L":" + std::to_wstring(port) + L"/dav/";
}

const char* usernameIssue(std::wstring_view user) {
    if (user.find_first_not_of(L" \r\n\t") == user.npos) return "请填写用户名";
    if (user.find(L':') != user.npos) return "不能包含冒号";
    return nullptr;
}

std::string authorization(const std::wstring& user, const std::wstring& password) {
    if (const char* issue = usernameIssue(user)) throw SettingError(Setting::username, issue);
    if (password.empty()) throw SettingError(Setting::password, "请填写密码");
    auto login = utf8(user + L":" + password);
    Bytes raw(login.begin(), login.end());
    SecureZeroMemory(login.data(), login.size());
    auto encoded = base64(raw);
    SecureZeroMemory(raw.data(), raw.size());
    encoded.insert(0, "Basic ");
    return encoded;
}

Server::Server(std::wstring prefix, Path root, std::string auth, std::function<void(ULONG)> finished,
               const DirectoryList& folders)
    : auth_(std::move(auth)) {
    try {
        if (root.empty()) throw SettingError(Setting::directory, "请选择数据目录");
        root = std::filesystem::absolute(root);
        const HTTPAPI_VERSION version{2, 0};
        check(HttpInitialize(version, HTTP_INITIALIZE_SERVER, nullptr));
        initialized_ = true;
        check(HttpCreateRequestQueue(version, nullptr, nullptr, 0, &queue_));
        check(HttpCreateServerSession(version, &session_, 0));
        check(HttpCreateUrlGroup(session_, &group_, 0));
        HTTP_BINDING_INFO binding{};
        binding.Flags.Present = 1;
        binding.RequestQueueHandle = queue_;
        check(HttpSetUrlGroupProperty(group_, HttpServerBindingProperty, &binding, sizeof(binding)));
        check(HttpAddUrlToUrlGroup(group_, prefix.c_str(), 0, 0));
        std::error_code ec;
        std::filesystem::create_directories(root, ec);
        if (ec) throw SettingError(Setting::directory, "无法创建或打开目录，请检查路径和权限");
        auto initial=std::make_shared<DirectoryRoutes>();
        initial->emplace("",std::make_shared<PublishedDirectory>(root));
        routes_.store(initial);
        updateDirectories(folders,{});
        worker_ = std::thread([this, finished = std::move(finished)] {
            ULONG error = ERROR_NOT_ENOUGH_MEMORY;
            try {
                error = receive();
            } catch (const std::exception&) {
            }
            finished(stopping_ ? NO_ERROR : error);
        });
    } catch (...) {
        release();
        throw;
    }
}

void Server::updateDirectories(const DirectoryList& folders,const std::function<void()>& persist) {
    // 只有 GUI 线程改路由。保留旧句柄直到请求结束，新目录验证或配置落盘失败均不发布。
    auto previous=routes_.load();
    auto next=std::make_shared<DirectoryRoutes>();
    next->emplace("",previous->at(""));
    for (const auto& name : folders) {
        auto key=utf8(name);
        auto old=previous->find(key);
        // 目录不可就地重命名或改绑：仍登记的名称复用原句柄。新名称只在固定的根目录下建一级。
        auto directory=old==previous->end() ? nullptr : old->second;
        if (!directory) {
            const auto path=previous->at("")->path()/name;
            if (!CreateDirectoryW(path.c_str(),nullptr) && GetLastError()!=ERROR_ALREADY_EXISTS)
                throw Fault("无法在数据目录下创建子目录，请检查写入权限。");
            directory=std::make_shared<PublishedDirectory>(path);
        }
        if (!next->emplace(key,std::move(directory)).second) throw Fault("共享目录名称重复。");
    }
    if (persist) persist();
    routes_.store(std::move(next));
}

ULONG Server::receive() {
    std::vector<BYTE> buffer(16384);
    HTTP_REQUEST_ID next{};
    while (!stopping_) {
        auto* request = reinterpret_cast<HTTP_REQUEST*>(buffer.data());
        ULONG need{};
        ULONG rc =
            HttpReceiveHttpRequest(queue_, next, 0, request, static_cast<ULONG>(buffer.size()), &need, nullptr);
        if (rc == ERROR_MORE_DATA) {
            next = request->RequestId;
            if (need > 65536) {
                HttpCancelHttpRequest(queue_, next, nullptr);
                next = 0;
            } else
                buffer.resize(need);
            continue;
        }
        next = 0;
        if (rc == ERROR_CONNECTION_INVALID) continue;
        if (rc != NO_ERROR) return rc;
        active_ = request->RequestId;
        if (!stopping_) serveRequest(queue_, *request, *routes_.load(), auth_);
        active_ = 0;
    }
    return NO_ERROR;
}

void Server::requestStop() {
    if (stopping_.exchange(true)) return;
    const auto id = active_.load();
    // 同时唤醒等待请求的线程及正在传输正文的连接，停止不依赖客户端继续发送数据。
    if (id) HttpCancelHttpRequest(queue_, id, nullptr);
    HttpShutdownRequestQueue(queue_);
}

void Server::release() {
    if (group_) HttpCloseUrlGroup(group_);
    if (session_) HttpCloseServerSession(session_);
    if (queue_) HttpCloseRequestQueue(queue_);
    routes_.store(nullptr);
    if (initialized_) HttpTerminate(HTTP_INITIALIZE_SERVER, nullptr);
    SecureZeroMemory(auth_.data(), auth_.size());
}
Server::~Server() {
    requestStop();
    if (worker_.joinable()) worker_.join();
    release();
}
} // namespace pb::davhost
