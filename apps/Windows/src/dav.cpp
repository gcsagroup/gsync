// Windows WebDAV 传输：校验目标地址后才向该端点发送凭据和同步数据。
#include <winsock2.h>
#include <ws2tcpip.h>
#include "vault.hpp"
#include "dav_directory.hpp"
#include "vault_transport.hpp"
#include "vault_wire.hpp"
#include <windows.h>
#include <winhttp.h>
#include <shlwapi.h>
#include <xmllite.h>

namespace pb {
namespace {
struct Http {
    HINTERNET value{};
    explicit Http(HINTERNET handle) : value(handle) {
        if (!value) throw Fault("无法连接服务器。");
    }
    ~Http() { WinHttpCloseHandle(value); }
    Http(const Http&) = delete;
    Http& operator=(const Http&) = delete;
};

template<class T> struct Com {
    T* value{};
    ~Com() { if (value) value->Release(); }
    T* operator->() const { return value; }
};

struct Address {
    std::wstring host, path;
    INTERNET_PORT port{};
    bool secure{};
};

// 回环之外，明文连接只允许用户直接填写的 RFC 1918 IPv4，端口由服务提供方配置。
// 比对标准点分十进制写法，避免 WinHTTP 与地址解析器对缩写或前导零的解释不同。
bool allowsPlainHttp(const Address& address) {
    if (address.host == L"127.0.0.1" || _wcsicmp(address.host.c_str(), L"localhost") == 0 ||
        address.host == L"[::1]" || address.host == L"::1") return true;
    IN_ADDR ip{};
    wchar_t canonical[INET_ADDRSTRLEN]{};
    if (InetPtonW(AF_INET, address.host.c_str(), &ip) != 1 ||
        !InetNtopW(AF_INET, &ip, canonical, INET_ADDRSTRLEN) || address.host != canonical) return false;
    const auto& octets = ip.S_un.S_un_b;
    return octets.s_b1 == 10 || (octets.s_b1 == 172 && octets.s_b2 >= 16 && octets.s_b2 <= 31) ||
        (octets.s_b1 == 192 && octets.s_b2 == 168);
}

Address parseURL(const std::wstring& url) {
    URL_COMPONENTS c{};
    c.dwStructSize = sizeof(c);
    c.dwSchemeLength = c.dwHostNameLength = c.dwUserNameLength = c.dwPasswordLength =
        c.dwUrlPathLength = c.dwExtraInfoLength = DWORD(-1);
    // WinHTTP 会把显式端口 0 作为默认端口连接，在传入凭据前先拒绝这种地址。
    if (!WinHttpCrackUrl(url.c_str(), static_cast<DWORD>(url.size()), 0, &c) ||
        (c.nScheme != INTERNET_SCHEME_HTTPS && c.nScheme != INTERNET_SCHEME_HTTP) ||
        !c.dwHostNameLength || !c.nPort || c.dwUserNameLength || c.dwPasswordLength || c.dwExtraInfoLength) {
        throw Fault("请输入完整的服务器地址。");
    }
    Address address{std::wstring(c.lpszHostName, c.dwHostNameLength),
        c.dwUrlPathLength ? std::wstring(c.lpszUrlPath, c.dwUrlPathLength) : L"/",
        c.nPort, c.nScheme == INTERNET_SCHEME_HTTPS};
    if (!address.secure && !allowsPlainHttp(address)) throw Fault("此服务器地址需要使用 HTTPS。");
    return address;
}

std::wstring trim(std::wstring_view value) {
    auto first = value.find_first_not_of(L" \r\n\t");
    return first == std::wstring_view::npos ? L"" :
        std::wstring(value.substr(first, value.find_last_not_of(L" \r\n\t") - first + 1));
}

std::wstring decodePath(const std::wstring& path) {
    wchar_t buffer[8192]{};
    DWORD length = static_cast<DWORD>(std::size(buffer));
    if (FAILED(UrlUnescapeW(const_cast<wchar_t*>(path.c_str()), buffer, &length, URL_UNESCAPE_AS_UTF8)) ||
        std::wstring_view(buffer, length).find(L'\0') != std::wstring_view::npos) throw Fault("服务器目录格式无效。");
    return {buffer, length};
}

bool unifiedName(std::string_view name) {
    return name == "manifest.pbv" || (name.size() == 68 && name.ends_with(".pbo") &&
           name.substr(0, 64).find_first_not_of("0123456789abcdef") == name.npos);
}

bool strongTag(std::string_view tag) {
    return tag.size() >= 2 && tag.size() <= 2048 && tag.front() == '"' && tag.back() == '"' &&
        std::all_of(tag.begin()+1, tag.end()-1, [](unsigned char c) { return c == 33 || (c >= 35 && c <= 126); });
}

class Dav final : public Storage, public VaultTransport {
public:
    Dav(std::wstring_view address, std::wstring_view user, std::wstring_view password)
        : address_(parseURL(trim(address))), session_(WinHttpOpen(L"Gsync/5 Windows",
            address_.secure ? WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY : WINHTTP_ACCESS_TYPE_NO_PROXY,
            WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0)),
          server_(WinHttpConnect(session_.value, address_.host.c_str(), address_.port, 0)) {
        if (!address_.path.ends_with(L'/')) address_.path += L'/';
        decodedRoot_ = decodePath(address_.path);
        auto credentials = utf8(user) + ":" + utf8(password);
        Bytes raw(credentials.begin(), credentials.end());
        auto encoded = base64(raw);
        authorization_ = L"Authorization: Basic " + wide(encoded) + L"\r\n";
        if (!raw.empty()) SecureZeroMemory(raw.data(), raw.size());
        SecureZeroMemory(credentials.data(), credentials.size());
        SecureZeroMemory(encoded.data(), encoded.size());
        if (!WinHttpSetTimeouts(session_.value, 10000, 10000, 15000, 20000)) throw Fault("无法初始化服务器连接。");
    }

    ~Dav() override {
        if (!authorization_.empty()) SecureZeroMemory(authorization_.data(), authorization_.size() * sizeof(wchar_t));
    }

    ObjectResponse fetch(std::string_view name, std::string_view previousTag) override {
        if (!unifiedName(name) || (!previousTag.empty() && !strongTag(previousTag))) throw Fault("保险库对象或版本标签无效。");
        std::wstring headers = L"Cache-Control: no-store\r\n";
        if (!previousTag.empty()) headers += L"If-None-Match: " + wide(previousTag) + L"\r\n";
        return send(L"GET", name, headers, {}, 2*1024*1024);
    }

    ObjectResponse publish(std::string_view name, const Bytes& body, std::string_view previousTag) override {
        if (!unifiedName(name) || body.size() > 2*1024*1024 || (!previousTag.empty() && !strongTag(previousTag)))
            throw Fault("保险库提交对象或版本标签无效。");
        auto headers = previousTag.empty() ? std::wstring(L"If-None-Match: *\r\n") : L"If-Match: " + wide(previousTag) + L"\r\n";
        return send(L"PUT", name, headers + L"Cache-Control: no-store\r\nContent-Type: application/octet-stream\r\n", body, 65536);
    }

    Bytes read(std::string_view name) override {
        auto response = send(L"GET", name, {}, {}, maxObject);
        check(response.code);
        return std::move(response.data);
    }

    bool create(std::string_view name, const Bytes& data) override {
        auto response = send(L"PUT", name, L"If-None-Match: *\r\nContent-Type: application/octet-stream\r\n", data, 65536);
        if (response.code == 409 || response.code == 412) return false;
        check(response.code);
        if (read(name) != data) throw Fault("写入服务器后数据校验失败。");
        return true;
    }

    // 清单缺失时仍需用目录请求区分可登录的服务器与无效地址。探测全程只读。
    bool hasVault(bool requireEmpty, std::string_view expectedIdentity) {
        const auto response=fetch("manifest.pbv",{});
        const auto status=response.code;
        if (status==200) {
            // 外层标识只用于提前提示。真正交换数据前仍须解密认证清单、核对双方身份。
            if (!expectedIdentity.empty() && wire::decode(response.data).value("id",std::string{})!=expectedIdentity)
                throw Fault("此目录属于其他保险库，请更换目录。");
            return true;
        }
        if (status!=404) {
            check(status);
            throw Fault("请检查服务器地址。");
        }
        readDirectory(requireEmpty);
        return false;
    }
    std::set<std::string> list() override {
        return readDirectory(false);
    }

private:
    // 旧格式的 list 只返回可读对象；建库前检查 DAV 返回的所有条目，不能过滤掉无关文件或子目录。
    std::set<std::string> readDirectory(bool requireEmpty) {
        const std::string body = R"(<d:propfind xmlns:d="DAV:"><d:prop><d:resourcetype/></d:prop></d:propfind>)";
        auto response = send(L"PROPFIND", "", L"Depth: 1\r\nContent-Type: application/xml; charset=utf-8\r\n",
            Bytes(body.begin(), body.end()), 8 * 1024 * 1024);
        check(response.code);
        if (response.code!=207) throw Fault("请检查服务器地址。");

        return parseDavDirectory(response.data, requireEmpty, [this](const auto& href) { return child(href); });
    }

    static void check(DWORD code) {
        if (code==401) throw Fault("请核对用户名和密码。");
        if (code==403) throw Fault("当前账号无权访问此目录。");
        if (code==404) throw Fault("找不到目录，请检查地址。");
        if (code < 200 || code >= 300) throw Fault("服务器请求失败（" + std::to_string(code) + "）。");
    }

    std::optional<std::string> child(const std::wstring& href) const {
        if (href.empty() || href.find_first_of(L"?#\\") != std::wstring::npos) return {};
        std::wstring path = href;
        if (href.find(L"://") != std::wstring::npos) {
            try {
                auto item = parseURL(href);
                if (item.port != address_.port || item.secure != address_.secure ||
                    _wcsicmp(item.host.c_str(), address_.host.c_str()) != 0) return {};
                path = item.path;
            } catch (const Fault&) { return {}; }
        } else if (href.starts_with(L"//")) return {};
        else if (!href.starts_with(L'/')) path = address_.path + href;
        auto decoded = decodePath(path);
        if (decoded+L"/"==decodedRoot_) return std::string{};
        if (!decoded.starts_with(decodedRoot_)) return {};
        return utf8(std::wstring_view(decoded).substr(decodedRoot_.size()));
    }

    ObjectResponse send(LPCWSTR method, std::string_view name, std::wstring_view extra, const Bytes& body, size_t limit) {
        if (!name.empty() && !objectName(name) && !unifiedName(name)) throw Fault("服务器文件名无效。");
        auto path = address_.path + wide(name);
        Http request(WinHttpOpenRequest(server_.value, method, path.c_str(), nullptr, WINHTTP_NO_REFERER,
            WINHTTP_DEFAULT_ACCEPT_TYPES, address_.secure ? WINHTTP_FLAG_SECURE : 0));
        DWORD disabled = WINHTTP_DISABLE_REDIRECTS | WINHTTP_DISABLE_COOKIES | WINHTTP_DISABLE_AUTHENTICATION;
        auto headers = authorization_ + std::wstring(extra);
        DWORD size = static_cast<DWORD>(body.size());
        BOOL sent = WinHttpSetOption(request.value, WINHTTP_OPTION_DISABLE_FEATURE, &disabled, sizeof(disabled)) &&
            WinHttpSendRequest(request.value, headers.c_str(), static_cast<DWORD>(headers.size()), const_cast<PUCHAR>(body.data()), size, size, 0);
        SecureZeroMemory(headers.data(), headers.size() * sizeof(wchar_t));
        if (!sent || !WinHttpReceiveResponse(request.value, nullptr)) throw Fault("连接服务器失败，请检查网络或证书。");

        ObjectResponse response{};
        DWORD length = sizeof(response.code);
        if (!WinHttpQueryHeaders(request.value, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
            WINHTTP_HEADER_NAME_BY_INDEX, &response.code, &length, WINHTTP_NO_HEADER_INDEX)) throw Fault("服务器响应无效。");
        if (response.code < 200 || response.code >= 300) return response;
        wchar_t tag[2049]{};
        DWORD tagLength = sizeof(tag);
        if (WinHttpQueryHeaders(request.value, WINHTTP_QUERY_ETAG, WINHTTP_HEADER_NAME_BY_INDEX, tag, &tagLength, WINHTTP_NO_HEADER_INDEX)) {
            auto text = utf8(std::wstring_view(tag, tagLength / sizeof(wchar_t)));
            if (strongTag(text)) response.etag = std::move(text);
        }
        unsigned char buffer[16384];
        for (;;) {
            DWORD read{};
            if (!WinHttpReadData(request.value, buffer, sizeof(buffer), &read)) throw Fault("读取服务器数据失败。");
            if (!read) break;
            if (read > limit - response.data.size()) throw Fault("服务器文件超过大小上限。");
            response.data.insert(response.data.end(), buffer, buffer + read);
        }
        return response;
    }

    Address address_;
    Http session_, server_;
    std::wstring decodedRoot_, authorization_;
};
}

// 只把 multistatus/response 的直接 href 看作目录项。锁信息和其他属性中的链接不参与目录判断。
std::set<std::string> parseDavDirectory(const Bytes& data, bool requireEmpty,
    const std::function<std::optional<std::string>(const std::wstring&)>& child) {
    constexpr auto invalid = "服务器返回的目录清单无效。";
    if (data.empty() || data.size() > 8 * 1024 * 1024) throw Fault(invalid);
    Com<IStream> stream;
    stream.value = SHCreateMemStream(data.data(), static_cast<UINT>(data.size()));
    Com<IXmlReader> reader;
    if (!stream.value || FAILED(CreateXmlReader(__uuidof(IXmlReader), reinterpret_cast<void**>(&reader.value), nullptr)) ||
        FAILED(reader->SetProperty(XmlReaderProperty_DtdProcessing, DtdProcessing_Prohibit)) ||
        FAILED(reader->SetProperty(XmlReaderProperty_MaxElementDepth, 32)) ||
        FAILED(reader->SetInput(stream.value))) throw Fault("服务器返回的目录清单无效。");

    std::set<std::string> names;
    XmlNodeType type{};
    HRESULT result;
    enum class Field { none, href, status };
    Field field = Field::none;
    bool response = false, found = false, self = false;
    std::wstring text;
    while ((result = reader->Read(&type)) == S_OK) {
        UINT depth{};
        if (FAILED(reader->GetDepth(&depth))) throw Fault(invalid);
        if (type == XmlNodeType_Element) {
            if (field != Field::none) throw Fault(invalid);
            if (depth > 2) continue;
            const wchar_t *name{}, *ns{};
            if (FAILED(reader->GetLocalName(&name, nullptr)) || FAILED(reader->GetNamespaceUri(&ns, nullptr)))
                throw Fault(invalid);
            const bool dav = ns && std::wstring_view(ns) == L"DAV:";
            if (depth == 0) {
                if (!dav || std::wstring_view(name) != L"multistatus" || reader->IsEmptyElement()) throw Fault(invalid);
            } else if (depth == 1 && std::wstring_view(name) == L"response") {
                if (!dav || reader->IsEmptyElement()) throw Fault(invalid);
                response = true;
                found = false;
            } else if (depth == 2 && response && dav) {
                if (std::wstring_view(name) == L"href") {
                    if (found) throw Fault(invalid);
                    field = Field::href;
                } else if (std::wstring_view(name) == L"status") {
                    field = Field::status;
                } else continue;
                if (reader->IsEmptyElement()) throw Fault(invalid);
                text.clear();
            }
        } else if (field != Field::none && (type == XmlNodeType_Text || type == XmlNodeType_CDATA)) {
            const wchar_t* value{};
            UINT length{};
            if (FAILED(reader->GetValue(&value, &length))) throw Fault(invalid);
            text.append(value, length);
        } else if (type == XmlNodeType_EndElement && field == Field::status) {
            // 直接状态针对资源本身。propstat 中可选属性的失败不能据此判定目录不可读。
            const auto line = trim(text);
            const auto space = line.find(L' ');
            if (!line.starts_with(L"HTTP/") || space == line.npos || line.size() < space + 4 ||
                line[space + 1] != L'2' || line.find_first_not_of(L"0123456789", space + 1) < space + 4 ||
                (line.size() > space + 4 && line[space + 4] != L' ')) throw Fault(invalid);
            field = Field::none;
        } else if (type == XmlNodeType_EndElement && field == Field::href) {
            field = Field::none;
            found = true;
            auto location = trim(text);
            if (location.empty()) throw Fault(invalid);
            auto name = child(location);
            if (requireEmpty && (!name || !name->empty()))
                throw Fault("此目录已有其他内容，请选择保险库目录或空目录。");
            if (name && name->empty()) self = true;
            else if (name && objectName(*name)) names.insert(std::move(*name));
        } else if (type == XmlNodeType_EndElement && depth == 1 && response) {
            if (!found) throw Fault(invalid);
            response = false;
        }
    }
    // 空的或截断的 207 不能证明目录可用，更不能作为在该位置创建保险库的依据。
    if (result != S_FALSE || !self) throw Fault(invalid);
    return names;
}

std::shared_ptr<Storage> webdav(std::wstring_view address, std::wstring_view user, std::wstring_view password) {
    return std::make_shared<Dav>(address, user, password);
}
bool inspectWebDAV(std::wstring_view address, std::wstring_view user, std::wstring_view password, bool requireEmpty,
                   std::string_view expectedIdentity) {
    return Dav(address,user,password).hasVault(requireEmpty,expectedIdentity);
}
std::shared_ptr<VaultTransport> vaultWebDAV(std::wstring_view address, std::wstring_view user, std::wstring_view password) {
    return std::make_shared<Dav>(address, user, password);
}
}
