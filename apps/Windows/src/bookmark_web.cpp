#include "bookmark_web.hpp"
#include "bookmark_reader.h"
#include <algorithm>
#include <array>
#include <chrono>
#include <charconv>
#include <fstream>
#include <mutex>
#include <shlwapi.h>
#include <string_view>
#include <thread>
#include <windows.h>
#include <winhttp.h>

namespace pb {
namespace {
constexpr size_t maxPage = 2 * 1024 * 1024;
void networkError() {
    auto error = GetLastError();
    switch (error) {
    case ERROR_WINHTTP_TIMEOUT: throw Fault("请求超时");
    case ERROR_WINHTTP_NAME_NOT_RESOLVED: throw Fault("无法解析域名");
    case ERROR_WINHTTP_SECURE_FAILURE: throw Fault("安全连接失败");
    case ERROR_WINHTTP_CANNOT_CONNECT: throw Fault("无法连接服务器");
    default: throw Fault("网络请求失败（WinHTTP " + std::to_string(error) + "）");
    }
}
struct Internet {
    HINTERNET handle;
    explicit Internet(HINTERNET h) : handle(h) {
        if (!h)
            networkError();
    }
    ~Internet() { WinHttpCloseHandle(handle); }
    Internet(const Internet &) = delete;
};
std::wstring header(HINTERNET h, DWORD key) {
    DWORD size{};
    WinHttpQueryHeaders(h, key, nullptr, nullptr, &size, nullptr);
    if (!size)
        return {};
    std::wstring value(size / sizeof(wchar_t), L'\0');
    if (!WinHttpQueryHeaders(h, key, nullptr, value.data(), &size, nullptr))
        return {};
    value.resize(size / sizeof(wchar_t));
    return value;
}
void checkCancel(const std::atomic_bool &cancelled) {
    if (cancelled)
        throw Fault("已取消");
}

bool printFileReady(const Path &file) {
    // 拒绝共享写入，避免在系统打印服务仍持有文件时发布半份 PDF。
    HANDLE reader = CreateFileW(file.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                                FILE_ATTRIBUTE_NORMAL, nullptr);
    if (reader == INVALID_HANDLE_VALUE)
        return false;
    std::array<char, 32> tail{};
    std::array<char, 5> head{};
    LARGE_INTEGER fromEnd{};
    fromEnd.QuadPart = -static_cast<LONGLONG>(tail.size());
    DWORD count{};
    const bool read = ReadFile(reader, head.data(), head.size(), &count, nullptr) && count == head.size() &&
                      std::string_view(head.data(), head.size()) == "%PDF-" &&
                      SetFilePointerEx(reader, fromEnd, nullptr, FILE_END) &&
                      ReadFile(reader, tail.data(), tail.size(), &count, nullptr) && count == tail.size();
    CloseHandle(reader);
    if (!read)
        return false;
    std::string_view end(tail.data(), tail.size());
    auto last = end.find_last_not_of(" \t\r\n");
    return last != end.npos && end.substr(0, last + 1).ends_with("%%EOF");
}

Path systemBrowser() {
    for (auto root : {L"ProgramFiles(x86)", L"ProgramFiles", L"LOCALAPPDATA"}) {
        std::array<wchar_t, 32768> path{};
        auto length = GetEnvironmentVariableW(root, path.data(), static_cast<DWORD>(path.size()));
        if (!length || length >= path.size())
            continue;
        for (auto relative :
             {L"Microsoft\\Edge\\Application\\msedge.exe", L"Google\\Chrome\\Application\\chrome.exe"}) {
            auto file = Path(path.data()) / relative;
            if (std::filesystem::is_regular_file(file))
                return file;
        }
    }
    throw Fault("生成网页 PDF 需要本机的 Microsoft Edge 或 Google Chrome");
}
std::wstring uniqueName() {
    GUID guid{};
    wchar_t id[40]{};
    if (FAILED(CoCreateGuid(&guid)) || !StringFromGUID2(guid, id, 40))
        throw Fault("无法创建导出暂存目录");
    return std::wstring(id + 1, 36);
}
// 私有浏览器只记录当前离线排版实际请求的标记。端口 1 由 Fetch 拦截。
bool recordUsage(const Path &file, const std::string &prefix, PBArchive *archive) {
    if (!std::filesystem::is_regular_file(file) || std::filesystem::file_size(file) > 64 * 1024 * 1024)
        return false;
    std::ifstream stream(file, std::ios::binary);
    auto log = Json::parse(stream, nullptr, false);
    if (log.is_discarded() || !log.contains("constants") || !log.contains("events"))
        return false;
    auto job = log.at("constants").at("logEventTypes").at("URL_REQUEST_START_JOB").get<int>();
    bool checked = false;
    std::set<size_t> used;
    for (const auto &event : log.at("events")) {
        if (event.value("type", -1) != job || !event.contains("params")) continue;
        const auto url = event.at("params").value("url", std::string{});
        if (!url.starts_with(prefix)) continue;
        auto id = url.substr(prefix.size());
        if (id == "check") checked = true;
        else {
            size_t index = 0;
            auto [end, error] = std::from_chars(id.data(), id.data() + id.size(), index);
            if (error == std::errc{} && end == id.data() + id.size()) used.insert(index);
        }
    }
    if (checked) for (auto id : used) pb_archive_mark_used(archive, id);
    return checked;
}

bool renderPage(const Path &target, const std::string &html, const std::atomic_bool &cancelled,
               PBArchive *archive = nullptr, bool printMedia = false) {
    std::string marker = archive ? pb_archive_usage_prefix(archive) : "";
    static std::mutex renderer;
    std::lock_guard lock(renderer);
    checkCancel(cancelled);
    auto browser = systemBrowser(),
         dir = std::filesystem::temp_directory_path() / (L"PBsync-print-" + uniqueName());
    if (!std::filesystem::create_directory(dir))
        throw Fault("无法创建导出暂存目录");
    PROCESS_INFORMATION process{};
    HANDLE job = nullptr;
    auto clean = [&] {
        if (job)
            CloseHandle(job);
        if (process.hThread)
            CloseHandle(process.hThread);
        if (process.hProcess)
            CloseHandle(process.hProcess);
        std::error_code ignore;
        std::filesystem::remove_all(dir, ignore);
    };
    try {
        auto input = dir / L"page.html", output = dir / L"page.pdf";
        std::ofstream stream(input, std::ios::binary);
        stream.write(html.data(), html.size());
        stream.close();
        if (!stream)
            throw Fault("无法暂存离线网页");
        std::vector<wchar_t> uri(32768);
        DWORD count = static_cast<DWORD>(uri.size());
        if (FAILED(UrlCreateFromPathW(input.c_str(), uri.data(), &count, 0)))
            throw Fault("无法打开本地网页");
        std::wstring args =
            L"\"" + browser.wstring() +
            L"\" --headless=new --disable-background-networking --disable-sync --disable-extensions "
            L"--disable-component-update --no-first-run --no-default-browser-check --no-pdf-header-footer "
            L"--print-to-pdf-no-header --user-data-dir=\"" +
            (dir / L"profile").wstring() + L"\" ";
        if (!marker.empty())
            args += L"--no-proxy-server --log-net-log=\"" + (dir / L"requests.json").wstring() + L"\" ";
        if (!marker.empty() && !printMedia)
            args += L"--window-size=960,900 --screenshot=\"" + (dir / L"screen.png").wstring() + L"\" ";
        else
            args += L"--print-to-pdf=\"" + output.wstring() + L"\" ";
        args += L"\"" + std::wstring(uri.data()) + L"\"";
        job = CreateJobObjectW(nullptr, nullptr);
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
        limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        if (!job || !SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limits, sizeof(limits)))
            throw Fault("无法启动独立的网页打印任务");
        STARTUPINFOW startup{};
        startup.cb = sizeof(startup);
        if (!CreateProcessW(browser.c_str(), args.data(), nullptr, nullptr, FALSE,
                            CREATE_NO_WINDOW | CREATE_SUSPENDED, nullptr, dir.c_str(), &startup, &process))
            throw Fault("无法启动系统浏览器");
        if (!AssignProcessToJobObject(job, process.hProcess) || ResumeThread(process.hThread) == DWORD(-1)) {
            TerminateProcess(process.hProcess, 1);
            throw Fault("无法启动网页打印任务");
        }
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(75);
        while (WaitForSingleObject(process.hProcess, 120) == WAIT_TIMEOUT) {
            checkCancel(cancelled);
            if (std::chrono::steady_clock::now() > deadline)
                throw Fault("网页排版超时");
        }
        bool checked = true;
        if (!marker.empty()) {
            checked = recordUsage(dir / L"requests.json", marker, archive);
        } else {
            if (!printFileReady(output)) throw Fault("系统浏览器未生成完整 PDF");
            std::filesystem::copy_file(output, target);
        }
        clean();
        return checked;
    } catch (...) {
        clean();
        throw;
    }
}

std::string decode(const std::string &bytes, const std::wstring &type) {
    auto pos = type.find(L"charset=");
    UINT code = CP_UTF8;
    if (pos != std::wstring::npos) {
        auto name = type.substr(pos + 8);
        if (name.starts_with(L'"'))
            name.erase(0, 1);
        name = name.substr(0, name.find_first_of(L"\"; \t"));
        if (name == L"iso-8859-1" || name == L"windows-1252")
            code = 1252;
        else if (name == L"gbk" || name == L"gb2312")
            code = 936;
        else if (name == L"gb18030")
            code = 54936;
        else if (name == L"big5")
            code = 950;
        else if (name == L"shift_jis")
            code = 932;
        else if (name != L"utf-8" && name != L"utf8" && name != L"us-ascii")
            throw Fault("无法识别网页字符编码");
    }
    if (bytes.empty())
        return {};
    auto outSize =
        MultiByteToWideChar(code, MB_ERR_INVALID_CHARS, bytes.data(), static_cast<int>(bytes.size()), nullptr, 0);
    if (!outSize)
        throw Fault("无法识别网页字符编码");
    if (code == CP_UTF8)
        return bytes;
    std::wstring out(outSize, L'\0');
    MultiByteToWideChar(code, MB_ERR_INVALID_CHARS, bytes.data(), static_cast<int>(bytes.size()), out.data(),
                        outSize);
    return utf8(out);
}

struct Response {
    std::wstring url, type;
    DWORD code;
    std::string bytes;
};
Response fetch(std::wstring url, bool check, size_t limit, const std::atomic_bool &cancelled,
               const std::string &origin = {}) {
    bool head = check, secureBefore = false;
    Internet session(WinHttpOpen(L"PBsync", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, nullptr, nullptr, 0));
    WinHttpSetTimeouts(session.handle, 4000, 5000, 6000, 8000);
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(15);
    for (int hop = 0; hop <= 10; ++hop) {
        checkCancel(cancelled);
        if (std::chrono::steady_clock::now() >= deadline)
            throw Fault("请求超时");
        if (!origin.empty() && !pb_archive_accepts_url(origin.c_str(), utf8(url).c_str()))
            throw Fault("网页资源地址不可用");
        URL_COMPONENTS parts{};
        parts.dwStructSize = sizeof(parts);
        parts.dwSchemeLength = parts.dwHostNameLength = parts.dwUserNameLength = parts.dwPasswordLength =
            parts.dwUrlPathLength = parts.dwExtraInfoLength = DWORD(-1);
        if (!WinHttpCrackUrl(url.c_str(), 0, 0, &parts) || !parts.dwHostNameLength || parts.dwUserNameLength ||
            parts.dwPasswordLength ||
            (parts.nScheme != INTERNET_SCHEME_HTTP && parts.nScheme != INTERNET_SCHEME_HTTPS))
            throw Fault("不支持此网址");
        bool secure = parts.nScheme == INTERNET_SCHEME_HTTPS;
        if (secureBefore && !secure)
            throw Fault("已阻止 HTTPS 降级跳转");
        secureBefore = secure;
        std::wstring host(parts.lpszHostName, parts.dwHostNameLength), path = L"/";
        if (parts.dwUrlPathLength)
            path.assign(parts.lpszUrlPath, parts.dwUrlPathLength);
        if (parts.dwExtraInfoLength)
            path.append(parts.lpszExtraInfo, parts.dwExtraInfoLength);
        path = path.substr(0, path.find(L'#'));
        Internet conn(WinHttpConnect(session.handle, host.c_str(), parts.nPort, 0));
        Internet req(WinHttpOpenRequest(conn.handle, head ? L"HEAD" : L"GET", path.c_str(), nullptr, nullptr,
                                        WINHTTP_DEFAULT_ACCEPT_TYPES, secure ? WINHTTP_FLAG_SECURE : 0));
        DWORD disable = WINHTTP_DISABLE_REDIRECTS | WINHTTP_DISABLE_COOKIES | WINHTTP_DISABLE_AUTHENTICATION;
        if (!WinHttpSetOption(req.handle, WINHTTP_OPTION_DISABLE_FEATURE, &disable, sizeof(disable)) ||
            !WinHttpSendRequest(req.handle, nullptr, 0, nullptr, 0, 0, 0) ||
            !WinHttpReceiveResponse(req.handle, nullptr))
            networkError();
        DWORD code{}, size = sizeof(code);
        if (!WinHttpQueryHeaders(req.handle, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, nullptr, &code,
                                 &size, nullptr))
            networkError();
        if (code == 301 || code == 302 || code == 303 || code == 307 || code == 308) {
            auto location = header(req.handle, WINHTTP_QUERY_LOCATION);
            std::array<wchar_t, 16384> next{};
            DWORD length = static_cast<DWORD>(next.size());
            if (location.empty() || FAILED(UrlCombineW(url.c_str(), location.c_str(), next.data(), &length, 0)))
                throw Fault("重定向地址无效");
            url.assign(next.data());
            continue;
        }
        if (head && (code == 400 || code == 403 || code == 405 || code == 501)) {
            head = false;
            continue;
        }
        if (check || code < 200 || code >= 300)
            return {url, {}, code, {}};
        auto type = header(req.handle, WINHTTP_QUERY_CONTENT_TYPE);
        CharLowerBuffW(type.data(), static_cast<DWORD>(type.size()));
        std::string bytes;
        std::array<char, 16384> buffer{};
        for (;;) {
            checkCancel(cancelled);
            if (std::chrono::steady_clock::now() >= deadline)
                throw Fault("请求超时");
            DWORD count{};
            if (!WinHttpReadData(req.handle, buffer.data(), buffer.size(), &count))
                networkError();
            if (!count)
                break;
            if (bytes.size() + count > limit)
                throw Fault(origin.empty() ? "网页超过 2 MB" : "资源超过 6 MB 限制");
            bytes.append(buffer.data(), count);
        }
        return {url, type, code, std::move(bytes)};
    }
    throw Fault("重定向过多");
}
WebPageResult page(const BookmarkURL &entry, size_t index, const std::string &format, const Path &folder,
                  const std::atomic_bool &cancelled) {
    auto result = fetch(wide(entry.url), format == "check", maxPage, cancelled);
    if (format == "check" || result.code < 200 || result.code >= 300)
        return {wide(pb_http_status(result.code)) + L" · HTTP " + std::to_wstring(result.code), {},
                result.code >= 200 && result.code < 300};
    auto mime = result.type.substr(0, result.type.find_first_of(L"; \t"));
    bool html = mime == L"text/html" || mime == L"application/xhtml+xml";
    bool nativePDF = mime == L"application/pdf" && format == "pdf";
    if (!html && !nativePDF && mime != L"text/plain")
        throw Fault("此内容类型无法转换");
    auto title = wide(entry.title).substr(0, 60);
    if (!title.empty() && IS_HIGH_SURROGATE(title.back()))
        title.pop_back();
    for (auto &c : title)
        if (c < 32 || wcschr(L"/\\:*?\"<>|", c))
            c = L'_';
    auto name = std::to_wstring(index + 1) + L"-" + title + L"." + wide(format);
    auto target = folder / name, partial = folder / (L"." + uniqueName() + L".part");
    auto imageName = L"images-" + uniqueName();
    WebPageResult report;
    bool usageChecked = true;
    if (std::filesystem::exists(target))
        throw Fault("文件已存在");
    try {
        if (nativePDF) {
            if (!result.bytes.starts_with("%PDF-"))
                throw Fault("网页未返回有效的 PDF");
        } else {
            auto text = decode(result.bytes, result.type), source = utf8(result.url);
            std::unique_ptr<PBArchive, decltype(&pb_archive_free)> archive(
                pb_archive_new(format.c_str(), entry.title.c_str(), source.c_str(), text.data(), text.size(),
                               html),
                pb_archive_free);
            if (!archive)
                throw Fault("没有可保存的静态正文");
            auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(90);
            size_t total = 0, i = 0;
            for (; i < pb_archive_count(archive.get()) && total < 32 * 1024 * 1024 &&
                               std::chrono::steady_clock::now() < deadline;
                 i++) {
                checkCancel(cancelled);
                try {
                    auto asset =
                        fetch(wide(pb_archive_url(archive.get(), i)), false, 6 * 1024 * 1024, cancelled, source);
                    if (asset.code >= 200 && asset.code < 300) {
                        total += asset.bytes.size();
                        pb_archive_supply(archive.get(), i, utf8(asset.url).c_str(), utf8(asset.type).c_str(),
                                          asset.bytes.data(), asset.bytes.size());
                    } else {
                        pb_archive_fail_http(archive.get(), i, asset.code);
                    }
                } catch (const Fault &e) {
                    checkCancel(cancelled);
                    pb_archive_fail(archive.get(), i, e.what());
                }
            }
            for (; i < pb_archive_count(archive.get()); ++i)
                pb_archive_fail(archive.get(), i, total >= 32 * 1024 * 1024 ?
                                "网页资源总量达到 32 MB 限制" : "网页资源下载时间已用完");
            std::unique_ptr<char, decltype(&pb_free_page)> rendered(
                pb_archive_finish(archive.get(), utf8(folder.wstring()).c_str(), utf8(imageName).c_str()),
                pb_free_page);
            if (!rendered)
                throw Fault("网页或图片无法保存");
            if (pb_archive_needs_usage(archive.get())) {
                usageChecked = false;
                auto layout = format == "pdf" ? PB_WINDOWS_PRINT : PB_WINDOWS_SCREEN;
                std::unique_ptr<char, decltype(&pb_free_page)> probe(
                    pb_archive_usage_document(archive.get(), layout), pb_free_page);
                if (probe) {
                    try {
                        usageChecked = renderPage({}, probe.get(), cancelled, archive.get(), layout == PB_WINDOWS_PRINT);
                    } catch (const std::exception &) { checkCancel(cancelled); }
                }
            }
            for (size_t id = 0; id < pb_archive_reference_count(archive.get()); ++id) {
                PBResourceIssue issue{};
                if (pb_archive_issue(archive.get(), id, &issue))
                    report.issues.push_back({wide(issue.name), wide(issue.url), wide(issue.reason)});
            }
            result.bytes = rendered.get();
        }
        checkCancel(cancelled);
        if (!nativePDF && format == "pdf")
            renderPage(partial, result.bytes, cancelled);
        else {
            std::ofstream stream(partial, std::ios::binary);
            stream.write(result.bytes.data(), static_cast<std::streamsize>(result.bytes.size()));
            stream.close();
            if (!stream)
                throw Fault("文件写入失败");
        }
        checkCancel(cancelled);
        if (!MoveFileW(partial.c_str(), target.c_str()))
            throw Fault("文件已存在或无法保存");
    } catch (...) {
        DeleteFileW(partial.c_str());
        std::error_code ignored;
        std::filesystem::remove_all(folder / imageName, ignored);
        throw;
    }
    auto missing = report.issues.size();
    auto warning = missing ? L"（页面使用的资源有 " + std::to_wstring(missing) + L" 项未能保存）" : L"";
    report.status = L"已保存 · " + name + warning + (usageChecked ? L"" : L"（未能核对样式资源）");
    report.succeeded = true;
    return report;
}
} // namespace

std::vector<WebPageResult> processPages(const std::vector<BookmarkURL> &pages, const std::string &format,
                                       const Path &folder, const std::atomic_bool &cancelled,
                                       const std::function<void()> &completed) {
    std::vector<WebPageResult> results(pages.size());
    std::atomic_size_t next{};
    std::vector<std::jthread> workers;
    for (size_t w = 0; w < std::min<size_t>(4, pages.size()); ++w)
        workers.emplace_back([&] {
            for (size_t i; !cancelled && (i = next.fetch_add(1)) < pages.size();) {
                try {
                    results[i] = page(pages[i], i, format, folder, cancelled);
                } catch (const Fault &error) {
                    results[i].status = wide(error.what());
                } catch (...) {
                    results[i].status = L"网页处理失败";
                }
                completed();
            }
        });
    for (auto &worker : workers)
        worker.join();
    return results;
}
} // namespace pb
