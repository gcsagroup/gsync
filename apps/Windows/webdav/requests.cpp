// PBsync 两个 WebDAV 库的协议处理。只接受同步对象名，PUT 完整收齐后以不覆盖方式发布。
#include "server.hpp"
#include <algorithm>
#include <charconv>

namespace pb::davhost {
namespace {
struct File {
    HANDLE handle;
    ~File() {
        if (handle != INVALID_HANDLE_VALUE) CloseHandle(handle);
    }
};
std::string_view header(const HTTP_REQUEST& request, HTTP_HEADER_ID id) {
    const auto& value = request.Headers.KnownHeaders[id];
    return value.pRawValue ? std::string_view(value.pRawValue, value.RawValueLength) : std::string_view{};
}
bool depthOne(const HTTP_REQUEST& request) {
    for (USHORT i = 0; i < request.Headers.UnknownHeaderCount; ++i) {
        const auto& h = request.Headers.pUnknownHeaders[i];
        if (h.NameLength == 5 && _strnicmp(h.pName, "Depth", 5) == 0)
            return std::string_view(h.pRawValue, h.RawValueLength) == "1";
    }
    return false;
}

void reply(HANDLE queue, HTTP_REQUEST_ID id, USHORT status, HTTP_DATA_CHUNK* body = nullptr, bool xml = false) {
    HTTP_RESPONSE response{};
    response.Version = HTTP_VERSION_1_1;
    response.StatusCode = status;
    if (body) {
        response.EntityChunkCount = 1;
        response.pEntityChunks = body;
    }
    std::string_view type = xml ? "application/xml; charset=utf-8" : "application/octet-stream";
    // 浏览器会将二进制响应交给下载流程。401 必须可直接显示，才能保留登录框等待输入。
    if (status >= 400) type = "text/plain; charset=utf-8";
    response.Headers.KnownHeaders[HttpHeaderContentType] = {static_cast<USHORT>(type.size()), type.data()};
    response.Headers.KnownHeaders[HttpHeaderCacheControl] = {8, "no-store"};
    if (status == 401) response.Headers.KnownHeaders[HttpHeaderWwwAuthenticate] = {20, "Basic realm=\"PBsync\""};
    ULONG sent{};
    // 提前拒绝的请求可能仍有正文；关闭其连接，避免把未消费的字节带入下一次请求。
    HttpSendHttpResponse(queue, id, status >= 400 ? HTTP_SEND_RESPONSE_FLAG_DISCONNECT : 0, &response, nullptr,
                         &sent, nullptr, 0, nullptr, nullptr);
}

// 旧测试服务也允许 UUID 形状不规范的历史文件名；仍严格限定长度、字符及扩展名。
bool storedObject(std::string_view name) {
    if (name == "space.pbsync") return true;
    if (name.size() < 36) return false;
    const auto suffix = name.substr(36);
    return (suffix == ".pbop" || suffix == ".pbatt") &&
           name.substr(0, 36).find_first_not_of("0123456789abcdef-") == name.npos;
}

void list(HANDLE queue, const HTTP_REQUEST& request, const Path& dir, std::string_view url) {
    if (!depthOne(request)) {
        reply(queue, request.RequestId, 400);
        return;
    }
    std::vector<std::string> names;
    for (const auto& item : std::filesystem::directory_iterator(dir)) {
        auto name = utf8(item.path().filename().wstring());
        DWORD flags = GetFileAttributesW(item.path().c_str());
        if (storedObject(name) && flags != INVALID_FILE_ATTRIBUTES &&
            !(flags & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY)))
            names.push_back(std::move(name));
    }
    std::ranges::sort(names);
    std::string xml = "<d:multistatus xmlns:d=\"DAV:\">";
    for (const auto& name : names)
        xml += "<d:response><d:href>" + std::string(url) + name + "</d:href></d:response>";
    xml += "</d:multistatus>";
    HTTP_DATA_CHUNK chunk{};
    chunk.DataChunkType = HttpDataChunkFromMemory;
    chunk.FromMemory.pBuffer = xml.data();
    chunk.FromMemory.BufferLength = static_cast<ULONG>(xml.size());
    reply(queue, request.RequestId, 207, &chunk, true);
}

void get(HANDLE queue, HTTP_REQUEST_ID id, const Path& path) {
    // 即使检查后文件被替换，也只打开链接本身；从同一个经过验证的句柄直接向 HTTP.sys 发送密文。
    File file{CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                          FILE_FLAG_OPEN_REPARSE_POINT, nullptr)};
    if (file.handle == INVALID_HANDLE_VALUE) {
        reply(queue, id, GetLastError() == ERROR_FILE_NOT_FOUND ? 404 : 403);
        return;
    }
    BY_HANDLE_FILE_INFORMATION info{};
    if (!GetFileInformationByHandle(file.handle, &info) ||
        (info.dwFileAttributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY))) {
        reply(queue, id, 403);
        return;
    }
    HTTP_DATA_CHUNK chunk{};
    chunk.DataChunkType = HttpDataChunkFromFileHandle;
    chunk.FromFileHandle.FileHandle = file.handle;
    chunk.FromFileHandle.ByteRange.Length.QuadPart = HTTP_BYTE_RANGE_TO_EOF;
    reply(queue, id, 200, (info.nFileSizeLow || info.nFileSizeHigh) ? &chunk : nullptr);
}

USHORT publish(const Path& target, const Bytes& body) {
    GUID guid{};
    wchar_t name[40]{};
    if (FAILED(CoCreateGuid(&guid)) || !StringFromGUID2(guid, name, 40)) return 500;
    Path pending = target.parent_path() / (std::wstring(L".pending-") + name);
    {
        File file{
            CreateFileW(pending.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr)};
        if (file.handle == INVALID_HANDLE_VALUE) return 500;
        DWORD written{};
        if (!WriteFile(file.handle, body.data(), static_cast<DWORD>(body.size()), &written, nullptr) ||
            written != body.size() || !FlushFileBuffers(file.handle)) {
            CloseHandle(file.handle);
            file.handle = INVALID_HANDLE_VALUE;
            DeleteFileW(pending.c_str());
            return 500;
        }
    }
    if (MoveFileExW(pending.c_str(), target.c_str(), MOVEFILE_WRITE_THROUGH)) return 201;
    DWORD error = GetLastError();
    DeleteFileW(pending.c_str());
    return error == ERROR_ALREADY_EXISTS || error == ERROR_FILE_EXISTS ? 412 : 500;
}

void put(HANDLE queue, const HTTP_REQUEST& request, const Path& path) {
    const auto id = request.RequestId;
    if (header(request, HttpHeaderIfNoneMatch) != "*") {
        reply(queue, id, 428);
        return;
    }
    auto length = header(request, HttpHeaderContentLength);
    unsigned size{};
    if (length.empty()) {
        reply(queue, id, 413);
        return;
    }
    auto parsed = std::from_chars(length.data(), length.data() + length.size(), size);
    if (parsed.ec != std::errc{} || parsed.ptr != length.data() + length.size() || size > 2 * 1024 * 1024) {
        reply(queue, id, 413);
        return;
    }
    auto flags = GetFileAttributesW(path.c_str());
    if (flags != INVALID_FILE_ATTRIBUTES) {
        reply(queue, id, flags & FILE_ATTRIBUTE_REPARSE_POINT ? 403 : 412);
        return;
    }
    Bytes body(size);
    ULONG offset = 0;
    while (offset < size) {
        ULONG got{};
        ULONG rc = HttpReceiveRequestEntityBody(queue, id, 0, body.data() + offset, size - offset, &got, nullptr);
        if (rc != NO_ERROR || !got) {
            reply(queue, id, 400);
            return;
        }
        offset += got;
    }
    reply(queue, id, publish(path, body));
}
} // namespace

void serveRequest(HANDLE queue, const HTTP_REQUEST& request, const Path& root, std::string_view auth) {
    const auto id = request.RequestId;
    try {
        auto value = header(request, HttpHeaderAuthorization);
        if (value.size() != auth.size()) {
            reply(queue, id, 401);
            return;
        }
        unsigned mismatch = 0;
        for (size_t i = 0; i < auth.size(); ++i)
            mismatch |= static_cast<unsigned char>(value[i] ^ auth[i]);
        if (mismatch) {
            reply(queue, id, 401);
            return;
        }
        std::string_view url(request.pRawUrl, request.RawUrlLength);
        std::string_view prefix;
        if (url.starts_with("/dav/bookmarks/"))
            prefix = "/dav/bookmarks/";
        else if (url.starts_with("/dav/vault/"))
            prefix = "/dav/vault/";
        else {
            reply(queue, id, 404);
            return;
        }
        const Path dir = root / (prefix == "/dav/bookmarks/" ? L"bookmarks" : L"vault");
        auto name = url.substr(prefix.size());
        if (!name.empty() && !storedObject(name)) {
            reply(queue, id, 404);
            return;
        }
        switch (request.Verb) {
        case HttpVerbPROPFIND:
            if (name.empty())
                list(queue, request, dir, prefix);
            else
                reply(queue, id, 400);
            break;
        case HttpVerbGET:
            if (name.empty())
                reply(queue, id, 404);
            else
                get(queue, id, dir / wide(name));
            break;
        case HttpVerbPUT:
            if (name.empty())
                reply(queue, id, 428);
            else
                put(queue, request, dir / wide(name));
            break;
        default:
            reply(queue, id, 405);
        }
    } catch (const std::exception&) {
        reply(queue, id, 500);
    }
}
} // namespace pb::davhost
