#include "bookmark_web.hpp"
#include "bookmark_reader.h"
#include <windows.h>
#include <winhttp.h>
#include <shlwapi.h>
#include <algorithm>
#include <array>
#include <chrono>
#include <fstream>
#include <mutex>
#include <string_view>
#include <thread>

namespace pb {
namespace {
constexpr size_t maxPage = 2 * 1024 * 1024;
void networkError() {
    if (GetLastError() == ERROR_WINHTTP_TIMEOUT) throw Fault("请求超时");
    throw Fault("无法连接网站，请检查网络或证书");
}
struct Internet {
    HINTERNET handle;
    explicit Internet(HINTERNET h) : handle(h) { if (!h) networkError(); }
    ~Internet() { WinHttpCloseHandle(handle); }
    Internet(const Internet&) = delete;
};
std::wstring header(HINTERNET h, DWORD key) {
    DWORD size{};
    WinHttpQueryHeaders(h, key, nullptr, nullptr, &size, nullptr);
    if (!size) return {};
    std::wstring value(size / sizeof(wchar_t), L'\0');
    if (!WinHttpQueryHeaders(h, key, nullptr, value.data(), &size, nullptr)) return {};
    value.resize(size / sizeof(wchar_t));
    return value;
}
void checkCancel(const std::atomic_bool& cancelled) { if (cancelled) throw Fault("已取消"); }

bool printFileReady(const Path& file) {
    // 拒绝共享写入，避免在系统打印服务仍持有文件时发布半份 PDF。
    HANDLE reader = CreateFileW(file.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (reader == INVALID_HANDLE_VALUE) return false;
    std::array<char, 32> tail{};
    std::array<char, 5> head{};
    LARGE_INTEGER fromEnd{};
    fromEnd.QuadPart = -static_cast<LONGLONG>(tail.size());
    DWORD count{};
    const bool read = ReadFile(reader, head.data(), head.size(), &count, nullptr) && count == head.size() &&
        std::string_view(head.data(), head.size()) == "%PDF-" && SetFilePointerEx(reader, fromEnd, nullptr, FILE_END) &&
        ReadFile(reader, tail.data(), tail.size(), &count, nullptr) && count == tail.size();
    CloseHandle(reader);
    if (!read) return false;
    std::string_view end(tail.data(), tail.size());
    auto last = end.find_last_not_of(" \t\r\n");
    return last != end.npos && end.substr(0, last + 1).ends_with("%%EOF");
}

void printPDF(const Path& target, const std::wstring& text, const std::atomic_bool& cancelled) {
    // 系统打印机逐份输出。其他工作线程仍可同时下载和解析网页。
    static std::mutex printer;
    std::lock_guard lock(printer);
    checkCancel(cancelled);
    HDC dc = CreateDCW(L"WINSPOOL", L"Microsoft Print to PDF", nullptr, nullptr);
    if (!dc) throw Fault("系统未启用 Microsoft Print to PDF");
    HFONT font = CreateFontW(-MulDiv(11, GetDeviceCaps(dc, LOGPIXELSY), 72), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, DEFAULT_QUALITY, DEFAULT_PITCH, L"Microsoft YaHei");
    auto old = SelectObject(dc, font);
    DOCINFOW job{}; job.cbSize = sizeof(job); job.lpszDocName = L"PBsync 网页"; job.lpszOutput = target.c_str();
    try {
        if (StartDocW(dc, &job) <= 0) throw Fault("无法启动 PDF 输出");
        TEXTMETRICW metrics{};
        if (!GetTextMetricsW(dc, &metrics)) throw Fault("无法读取字体");
        const int x = GetDeviceCaps(dc, LOGPIXELSX) / 2, y = GetDeviceCaps(dc, LOGPIXELSY) / 2;
        const int width = GetDeviceCaps(dc, HORZRES) - 2 * x, bottom = GetDeviceCaps(dc, VERTRES) - y;
        const int line = metrics.tmHeight + std::max(1L, metrics.tmHeight / 5);
        size_t start = 0;
        while (start < text.size()) {
            checkCancel(cancelled);
            if (StartPage(dc) <= 0) throw Fault("PDF 分页失败");
            SelectObject(dc, font);
            for (int top = y; top + line <= bottom && start < text.size(); top += line) {
                auto end = text.find(L'\n', start);
                if (end == std::wstring::npos) end = text.size();
                if (end == start) { ++start; continue; }
                int available = static_cast<int>(std::min<size_t>(end - start, 8192)), fit{};
                SIZE bounds{};
                if (!GetTextExtentExPointW(dc, text.data() + start, available, width, &fit, nullptr, &bounds) || fit < 1)
                    throw Fault("PDF 排版失败");
                if (start + fit < end) {
                    if (IS_HIGH_SURROGATE(text[start + fit - 1])) --fit;
                    if (fit < 1) fit = std::min(2, available);
                }
                if (!TextOutW(dc, x, top, text.data() + start, fit)) throw Fault("PDF 文本输出失败");
                start += fit;
                if (start == end && start < text.size()) ++start;
            }
            if (EndPage(dc) <= 0) throw Fault("PDF 分页失败");
        }
        if (EndDoc(dc) <= 0) throw Fault("PDF 保存失败");
    } catch (...) {
        AbortDoc(dc); SelectObject(dc, old); DeleteObject(font); DeleteDC(dc); throw;
    }
    SelectObject(dc, old); DeleteObject(font); DeleteDC(dc);
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(45);
    while (!printFileReady(target)) {
        checkCancel(cancelled);
        if (std::chrono::steady_clock::now() >= deadline) throw Fault("系统打印机未生成完整的 PDF，请重试");
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
}

std::string decode(const std::string& bytes, const std::wstring& type) {
    auto pos = type.find(L"charset=");
    UINT code = CP_UTF8;
    if (pos != std::wstring::npos) {
        auto name = type.substr(pos + 8);
        if (name.starts_with(L'"')) name.erase(0, 1);
        name = name.substr(0, name.find_first_of(L"\"; \t"));
        if (name == L"iso-8859-1" || name == L"windows-1252") code = 1252;
        else if (name == L"gbk" || name == L"gb2312") code = 936;
        else if (name == L"gb18030") code = 54936;
        else if (name == L"big5") code = 950;
        else if (name == L"shift_jis") code = 932;
        else if (name != L"utf-8" && name != L"utf8" && name != L"us-ascii") throw Fault("无法识别网页字符编码");
    }
    if (bytes.empty()) return {};
    auto outSize = MultiByteToWideChar(code, MB_ERR_INVALID_CHARS, bytes.data(), static_cast<int>(bytes.size()), nullptr, 0);
    if (!outSize) throw Fault("无法识别网页字符编码");
    if (code == CP_UTF8) return bytes;
    std::wstring out(outSize, L'\0');
    MultiByteToWideChar(code, MB_ERR_INVALID_CHARS, bytes.data(), static_cast<int>(bytes.size()), out.data(), outSize);
    return utf8(out);
}

std::wstring page(const BookmarkURL& entry, size_t index, const std::string& format,
                  const Path& folder, const std::atomic_bool& cancelled) {
    auto url = wide(entry.url);
    bool check = format == "check", head = check, secureBefore = false;
    Internet session(WinHttpOpen(L"PBsync", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, nullptr, nullptr, 0));
    WinHttpSetTimeouts(session.handle, 4000, 5000, 6000, 8000);
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(15);
    for (int hop = 0; hop <= 10; ++hop) {
        checkCancel(cancelled);
        if (std::chrono::steady_clock::now() >= deadline) throw Fault("请求超时");
        URL_COMPONENTS parts{}; parts.dwStructSize = sizeof(parts);
        parts.dwSchemeLength = parts.dwHostNameLength = parts.dwUserNameLength = parts.dwPasswordLength =
            parts.dwUrlPathLength = parts.dwExtraInfoLength = DWORD(-1);
        if (!WinHttpCrackUrl(url.c_str(), 0, 0, &parts) || !parts.dwHostNameLength || parts.dwUserNameLength ||
            parts.dwPasswordLength || (parts.nScheme != INTERNET_SCHEME_HTTP && parts.nScheme != INTERNET_SCHEME_HTTPS))
            throw Fault("不支持此网址");
        bool secure = parts.nScheme == INTERNET_SCHEME_HTTPS;
        if (secureBefore && !secure) throw Fault("已阻止 HTTPS 降级跳转");
        secureBefore = secure;
        std::wstring host(parts.lpszHostName, parts.dwHostNameLength), path = L"/";
        if (parts.dwUrlPathLength) path.assign(parts.lpszUrlPath, parts.dwUrlPathLength);
        if (parts.dwExtraInfoLength) path.append(parts.lpszExtraInfo, parts.dwExtraInfoLength);
        path = path.substr(0, path.find(L'#'));
        Internet conn(WinHttpConnect(session.handle, host.c_str(), parts.nPort, 0));
        Internet req(WinHttpOpenRequest(conn.handle, head ? L"HEAD" : L"GET", path.c_str(), nullptr, nullptr,
            WINHTTP_DEFAULT_ACCEPT_TYPES, secure ? WINHTTP_FLAG_SECURE : 0));
        DWORD disable = WINHTTP_DISABLE_REDIRECTS | WINHTTP_DISABLE_COOKIES | WINHTTP_DISABLE_AUTHENTICATION;
        if (!WinHttpSetOption(req.handle, WINHTTP_OPTION_DISABLE_FEATURE, &disable, sizeof(disable)) ||
            !WinHttpSendRequest(req.handle, nullptr, 0, nullptr, 0, 0, 0) || !WinHttpReceiveResponse(req.handle, nullptr))
            networkError();
        DWORD code{}, size = sizeof(code);
        if (!WinHttpQueryHeaders(req.handle, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
            nullptr, &code, &size, nullptr)) networkError();
        if (code == 301 || code == 302 || code == 303 || code == 307 || code == 308) {
            auto location = header(req.handle, WINHTTP_QUERY_LOCATION);
            std::array<wchar_t, 16384> next{}; DWORD length = static_cast<DWORD>(next.size());
            if (location.empty() || FAILED(UrlCombineW(url.c_str(), location.c_str(), next.data(), &length, 0)))
                throw Fault("重定向地址无效");
            url.assign(next.data()); continue;
        }
        if (head && (code == 400 || code == 403 || code == 405 || code == 501)) { head = false; continue; }
        if (check || code < 200 || code >= 300) return wide(pb_http_status(code)) + L" · HTTP " + std::to_wstring(code);
        auto type = header(req.handle, WINHTTP_QUERY_CONTENT_TYPE);
        CharLowerBuffW(type.data(), static_cast<DWORD>(type.size()));
        auto mime = type.substr(0, type.find_first_of(L"; \t"));
        bool html = mime == L"text/html" || mime == L"application/xhtml+xml";
        bool pdf = mime == L"application/pdf" && format == "pdf";
        if (!html && !pdf && mime != L"text/plain") throw Fault("此内容类型无法转换");
        std::string bytes;
        std::array<char, 16384> buffer{};
        for (;;) {
            checkCancel(cancelled);
            if (std::chrono::steady_clock::now() >= deadline) throw Fault("请求超时");
            DWORD count{};
            if (!WinHttpReadData(req.handle, buffer.data(), buffer.size(), &count)) networkError();
            if (!count) break;
            if (bytes.size() + count > maxPage) throw Fault("网页超过 2 MB");
            bytes.append(buffer.data(), count);
        }
        if (pdf && !bytes.starts_with("%PDF-")) throw Fault("网页未返回有效的 PDF");
        if (!pdf) {
            bytes = decode(bytes, type);
            std::unique_ptr<char, decltype(&pb_free_page)> result(pb_read_page(format.c_str(), entry.title.c_str(),
                utf8(url).c_str(), bytes.data(), bytes.size(), html), pb_free_page);
            if (!result) throw Fault("没有可保存的静态正文");
            bytes = result.get();
        }
        auto title = wide(entry.title).substr(0, 60);
        if (!title.empty() && IS_HIGH_SURROGATE(title.back())) title.pop_back();
        for (auto& c : title) if (c < 32 || wcschr(L"/\\:*?\"<>|", c)) c = L'_';
        auto name = std::to_wstring(index + 1) + L"-" + title + L"." + wide(format);
        auto target = folder / name, partial = folder / (name + L".part");
        try {
            if (!pdf && format == "pdf") printPDF(partial, wide(bytes), cancelled);
            else {
                std::ofstream stream(partial, std::ios::binary | std::ios::trunc);
                stream.write(bytes.data(), static_cast<std::streamsize>(bytes.size())); stream.close();
                if (!stream) throw Fault("文件写入失败");
            }
            checkCancel(cancelled);
            if (!MoveFileW(partial.c_str(), target.c_str())) throw Fault("文件已存在或无法保存");
        } catch (...) { DeleteFileW(partial.c_str()); throw; }
        return L"已保存 · " + name;
    }
    throw Fault("重定向过多");
}
}

std::vector<std::wstring> processPages(const std::vector<BookmarkURL>& pages, const std::string& format,
        const Path& folder, const std::atomic_bool& cancelled, const std::function<void()>& completed) {
    std::vector<std::wstring> results(pages.size());
    std::atomic_size_t next{};
    std::vector<std::jthread> workers;
    for (size_t w = 0; w < std::min<size_t>(4, pages.size()); ++w) workers.emplace_back([&] {
        for (size_t i; !cancelled && (i = next.fetch_add(1)) < pages.size();) {
            try { results[i] = page(pages[i], i, format, folder, cancelled); }
            catch (const Fault& error) { results[i] = wide(error.what()); }
            catch (...) { results[i] = L"网页处理失败"; }
            completed();
        }
    });
    for (auto& worker : workers) worker.join();
    return results;
}
}
