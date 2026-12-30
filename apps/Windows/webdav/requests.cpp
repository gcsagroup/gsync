// HTTP.sys 只传输密文。新版按内容寻址不可变对象，只有版本清单允许条件替换。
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
std::string_view depth(const HTTP_REQUEST& request) {
    for (USHORT i = 0; i < request.Headers.UnknownHeaderCount; ++i) {
        const auto& h = request.Headers.pUnknownHeaders[i];
        if (h.NameLength == 5 && _strnicmp(h.pName, "Depth", 5) == 0)
            return std::string_view(h.pRawValue, h.RawValueLength);
    }
    return {};
}

void reply(HANDLE queue, HTTP_REQUEST_ID id, USHORT status, HTTP_DATA_CHUNK* body = nullptr, bool xml = false,
           std::string_view etag = {}) {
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
    if (!etag.empty())
        response.Headers.KnownHeaders[HttpHeaderEtag] = {static_cast<USHORT>(etag.size()), etag.data()};
    if (status == 401) {
        // realm 会直接显示在客户端的登录框，按字节数填写 HTTP.sys 的响应头长度。
        constexpr std::string_view challenge = "Basic realm=\"Gsync\"";
        response.Headers.KnownHeaders[HttpHeaderWwwAuthenticate] = {static_cast<USHORT>(challenge.size()), challenge.data()};
    }
    ULONG sent{};
    // 提前拒绝的请求可能仍有正文；关闭其连接，避免把未消费的字节带入下一次请求。
    HttpSendHttpResponse(queue, id, status >= 400 ? HTTP_SEND_RESPONSE_FLAG_DISCONNECT : 0, &response, nullptr,
                         &sent, nullptr, 0, nullptr, nullptr);
}

// 目录只有清单和不可变密文块，不接受子路径以及路径编码。
bool storedObject(std::string_view name) {
    return name == "manifest.pbv" || (name.size() == 68 && name.ends_with(".pbo") &&
           name.substr(0, 64).find_first_not_of("0123456789abcdef") == name.npos);
}

// 地址段只用于查找本机已登记的名称。文件操作始终使用路由持有的路径和白名单对象名。
std::optional<std::string> segmentName(std::string_view segment) {
    std::string name;
    for (size_t i=0;i<segment.size();++i) {
        if (segment[i]!='%') { name.push_back(segment[i]); continue; }
        if (i+2>=segment.size()) return {};
        unsigned byte{};
        auto end=segment.data()+i+3;
        auto parsed=std::from_chars(segment.data()+i+1,end,byte,16);
        if (parsed.ec!=std::errc{} || parsed.ptr!=end) return {};
        name.push_back(static_cast<char>(byte));
        i+=2;
    }
    return name;
}

// Depth 0 只报告目录本身。根目录同时保留旧库对象，并列出显式发布的子目录。
void list(HANDLE queue,const HTTP_REQUEST& request,const Path& dir,const std::string& url,const DirectoryRoutes& routes) {
    auto requested=depth(request);
    if (requested!="0" && requested!="1") {
        reply(queue,request.RequestId,400);
        return;
    }
    std::string xml="<d:multistatus xmlns:d=\"DAV:\">";
    auto append=[&](const std::string& href,bool collection) {
        xml+="<d:response><d:href>"+href+"</d:href><d:propstat><d:prop><d:resourcetype>";
        if (collection) xml+="<d:collection/>";
        xml+="</d:resourcetype></d:prop><d:status>HTTP/1.1 200 OK</d:status></d:propstat></d:response>";
    };
    append(url,true);
    if (requested=="1") {
        if (url=="/dav/") for (const auto& [name,folder] : routes)
            if (!name.empty()) append(url+directorySegment(wide(name))+"/",true);
        std::vector<std::string> names;
        for (const auto& item : std::filesystem::directory_iterator(dir)) {
            auto name=utf8(item.path().filename().wstring());
            DWORD flags=GetFileAttributesW(item.path().c_str());
            if (storedObject(name) && flags!=INVALID_FILE_ATTRIBUTES && !(flags & (FILE_ATTRIBUTE_REPARSE_POINT|FILE_ATTRIBUTE_DIRECTORY)))
                names.push_back(std::move(name));
        }
        std::ranges::sort(names);
        for (const auto& name : names) append(url+name,false);
    }
    xml+="</d:multistatus>";
    HTTP_DATA_CHUNK chunk{};
    chunk.DataChunkType = HttpDataChunkFromMemory;
    chunk.FromMemory.pBuffer = xml.data();
    chunk.FromMemory.BufferLength = static_cast<ULONG>(xml.size());
    reply(queue, request.RequestId, 207, &chunk, true);
}

constexpr unsigned maxChunkBytes = 2 * 1024 * 1024;

// 清单的 ETag 由实际发送的密文字节决定。同一份清单在服务重启后也有相同强标签。
std::string manifestTag(const Bytes& data) {
    return "\"" + base64(sha256(data)) + "\"";
}

std::string manifestTag(HANDLE file, DWORD size) {
    if (size > maxChunkBytes) throw Fault("清单超过大小上限");
    Bytes data(size);
    DWORD count{};
    if (size && (!ReadFile(file, data.data(), size, &count, nullptr) || count != size))
        throw Fault("清单读取不完整");
    return manifestTag(data);
}

void get(HANDLE queue, const HTTP_REQUEST& request, const Path& path, bool manifest) {
    const auto id = request.RequestId;
    // 即使检查后文件被替换，也只打开链接本身；从同一个经过验证的句柄直接向 HTTP.sys 发送密文。
    File file{CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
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
    // 目录也可能由用户手工恢复。核对已打开的文件大小，不能向客户端发送超出写入上限的对象。
    if (info.nFileSizeHigh || info.nFileSizeLow > maxChunkBytes) {
        reply(queue, id, 413);
        return;
    }
    HTTP_DATA_CHUNK chunk{};
    chunk.DataChunkType = HttpDataChunkFromFileHandle;
    chunk.FromFileHandle.FileHandle = file.handle;
    chunk.FromFileHandle.ByteRange.Length.QuadPart = HTTP_BYTE_RANGE_TO_EOF;
    const auto tag = manifest ? manifestTag(file.handle, info.nFileSizeLow) : std::string{};
    const auto none = header(request, HttpHeaderIfNoneMatch);
    if (none == "*" || (manifest && none == tag)) {
        reply(queue, id, 304, nullptr, false, tag);
        return;
    }
    reply(queue, id, 200, info.nFileSizeLow ? &chunk : nullptr, false, tag);
}

USHORT publish(const Path& target, const Bytes& body, bool replace) {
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
    const DWORD flags = MOVEFILE_WRITE_THROUGH | (replace ? MOVEFILE_REPLACE_EXISTING : 0);
    if (MoveFileExW(pending.c_str(), target.c_str(), flags)) return replace ? 204 : 201;
    DWORD error = GetLastError();
    DeleteFileW(pending.c_str());
    return error == ERROR_ALREADY_EXISTS || error == ERROR_FILE_EXISTS ? 412 : 500;
}

void put(HANDLE queue, const HTTP_REQUEST& request, const Path& path) {
    const auto id = request.RequestId;
    // 清单和不可变对象必须完整发布，不能将范围写入误作完整对象。
    if (!header(request, HttpHeaderContentRange).empty()) {
        reply(queue, id, 400);
        return;
    }
    const bool manifest = path.filename() == L"manifest.pbv";
    const auto match = header(request, HttpHeaderIfMatch);
    const auto none = header(request, HttpHeaderIfNoneMatch);
    const bool replace = manifest && !match.empty() && none.empty();
    if (!replace && !(none == "*" && match.empty())) {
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
    if (parsed.ec != std::errc{} || parsed.ptr != length.data() + length.size() || size > maxChunkBytes) {
        reply(queue, id, 413);
        return;
    }
    auto flags = GetFileAttributesW(path.c_str());
    if (flags != INVALID_FILE_ATTRIBUTES && (flags & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY))) {
        reply(queue, id, 403);
        return;
    }
    if (replace != (flags != INVALID_FILE_ATTRIBUTES)) {
        reply(queue, id, 412);
        return;
    }
    if (replace) {
        File current{CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                                 FILE_FLAG_OPEN_REPARSE_POINT, nullptr)};
        BY_HANDLE_FILE_INFORMATION info{};
        if (current.handle == INVALID_HANDLE_VALUE || !GetFileInformationByHandle(current.handle, &info) ||
            (info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) || info.nFileSizeHigh) {
            reply(queue, id, 403);
            return;
        }
        if (match != manifestTag(current.handle, info.nFileSizeLow)) {
            reply(queue, id, 412);
            return;
        }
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
    if (!manifest) {
        static constexpr char digits[] = "0123456789abcdef";
        std::string name;
        for (auto byte : sha256(body)) {
            name += digits[byte >> 4];
            name += digits[byte & 15];
        }
        if (path.filename() != wide(name + ".pbo")) {
            reply(queue, id, 400);
            return;
        }
    }
    // 使用本次提交的密文计算回执，不能重新打开路径后误报另一写入者的版本。
    const auto tag = manifest ? manifestTag(body) : std::string{};
    const auto status = publish(path, body, replace);
    reply(queue, id, status, nullptr, false, status == 201 || status == 204 ? tag : std::string_view{});
}
} // namespace

void serveRequest(HANDLE queue, const HTTP_REQUEST& request, const DirectoryRoutes& routes, std::string_view auth) {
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
        constexpr std::string_view prefix = "/dav/";
        if (!url.starts_with(prefix)) {
            reply(queue, id, 404);
            return;
        }
        auto name = url.substr(prefix.size());
        auto route=routes.find("");
        std::string collectionUrl(prefix);
        const auto slash=name.find('/');
        if (slash!=name.npos) {
            auto key=segmentName(name.substr(0,slash));
            if (!key || key->empty() || (route=routes.find(*key))==routes.end()) {
                reply(queue,id,404);
                return;
            }
            collectionUrl+=directorySegment(wide(route->first))+"/";
            name.remove_prefix(slash+1);
        }
        const auto& root=route->second->path();
        if (!name.empty() && !storedObject(name)) {
            reply(queue, id, 404);
            return;
        }
        switch (request.Verb) {
        case HttpVerbPROPFIND:
            if (name.empty())
                list(queue, request, root, collectionUrl, routes);
            else
                reply(queue, id, 400);
            break;
        case HttpVerbGET:
            if (name.empty())
                reply(queue, id, 404);
            else
                get(queue, request, root / wide(name), name == "manifest.pbv");
            break;
        case HttpVerbPUT:
            if (name.empty())
                reply(queue, id, 428);
            else
                put(queue, request, root / wide(name));
            break;
        default:
            reply(queue, id, 405);
        }
    } catch (const std::exception&) {
        reply(queue, id, 500);
    }
}
} // namespace pb::davhost
