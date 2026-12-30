// 共享网页归档入口。只发现和转换资源，网络下载与访问授权由各端调用方负责。
#include "archive_internal.hpp"
#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <random>
#include <stdexcept>

namespace archive {
Text lower(Text value) {
    for (char &c : value)
        if (c >= 'A' && c <= 'Z')
            c += 'a' - 'A';
    return value;
}
Text trim(const Text &value) {
    auto first = value.find_first_not_of(" \t\r\n\f");
    return first == Text::npos ? "" : value.substr(first, value.find_last_not_of(" \t\r\n\f") - first + 1);
}
Text escape(const Text &value) {
    Text out;
    for (char c : value) {
        switch (c) {
        case '&':
            out += "&amp;";
            break;
        case '<':
            out += "&lt;";
            break;
        case '>':
            out += "&gt;";
            break;
        case '"':
            out += "&quot;";
            break;
        default:
            out += c;
        }
    }
    return out;
}
Text absolute(const Text &base, Text link) {
    link = trim(link);
    if (link.empty() || link.size() > 16384)
        return {};
    for (unsigned char c : link)
        if (c < 32 || c == 127 || c == '\\' || c == '<' || c == '>')
            return {};
    auto scheme = base.find("://");
    if (scheme == Text::npos)
        return {};
    auto root = base.substr(0, base.find_first_of("/?#", scheme + 3));
    Text path = base.substr(0, base.find_first_of("?#"));
    auto first = link.find_first_of(":/?#");
    if (link.compare(0, 2, "//") == 0)
        link = base.substr(0, scheme + 1) + link;
    else if (link.front() == '/')
        link = root + link;
    else if (link.front() == '?')
        link = path + link;
    else if (link.front() == '#')
        link = base.substr(0, base.find('#')) + link;
    else if (first == Text::npos || link[first] != ':')
        link = (path == root ? root + "/" : path.substr(0, path.rfind('/') + 1)) + link;
    auto sep = link.find("://");
    if (sep == Text::npos || (lower(link.substr(0, sep)) != "http" && lower(link.substr(0, sep)) != "https"))
        return {};
    auto start = sep + 3, end = link.find_first_of("/?#", start);
    auto auth = link.substr(start, end - start);
    if (auth.empty() || auth.find_first_of("@ %") != Text::npos)
        return {};
    // 样式表常用 ../fonts。先按网页地址的路径规则解析，再交给各平台网络栈。
    if (end != Text::npos && link[end] == '/') {
        auto next = link.find_first_of("?#", end);
        auto rawPath = link.substr(end + 1, next == Text::npos ? Text::npos : next - end - 1);
        std::vector<Text> segments;
        for (size_t offset = 0;;) {
            auto slash = rawPath.find('/', offset);
            auto part = rawPath.substr(offset, slash == Text::npos ? Text::npos : slash - offset);
            const auto folded = lower(part);
            bool single = folded == "." || folded == "%2e";
            bool parent = folded == ".." || folded == ".%2e" || folded == "%2e." || folded == "%2e%2e";
            if (parent && !segments.empty())
                segments.pop_back();
            if ((!single && !parent) || slash == Text::npos)
                segments.push_back(single || parent ? "" : part);
            if (slash == Text::npos)
                break;
            offset = slash + 1;
        }
        Text normalized;
        for (const auto &part : segments)
            normalized += "/" + part;
        link.replace(end, next == Text::npos ? Text::npos : next - end, normalized);
    }
    Text encoded;
    for (char c : link) {
        if (c == ' ')
            encoded += "%20";
        else
            encoded += c;
    }
    return encoded;
}
Text attribute(const Node *n, const char *key) {
    if (!n || n->type != GUMBO_NODE_ELEMENT)
        return {};
    auto a = gumbo_get_attribute(&n->v.element.attributes, key);
    return a ? a->value : "";
}
std::vector<const Node *> children(const Node *n) {
    std::vector<const Node *> result;
    if (n && n->type == GUMBO_NODE_ELEMENT) {
        auto &v = n->v.element.children;
        result.reserve(v.length);
        for (unsigned i = 0; i < v.length; i++)
            result.push_back(static_cast<const Node *>(v.data[i]));
    }
    return result;
}
Text tag(const Node *n) {
    if (!n || n->type != GUMBO_NODE_ELEMENT)
        return {};
    auto &e = n->v.element;
    Text name = gumbo_normalized_tagname(e.tag);
    if (name.empty()) {
        auto piece = e.original_tag;
        gumbo_tag_from_original_text(&piece);
        if (piece.data)
            name.assign(piece.data, piece.length);
    }
    return lower(name);
}
Text rawText(const Node *n, unsigned depth) {
    if (!n || depth > 192)
        return {};
    if (n->type == GUMBO_NODE_TEXT || n->type == GUMBO_NODE_WHITESPACE || n->type == GUMBO_NODE_CDATA)
        return n->v.text.text;
    if (tag(n) == "br")
        return "\n";
    Text result;
    for (auto c : children(n))
        result += rawText(c, depth + 1);
    return result;
}
Text imageSource(const Node *n) {
    for (auto name : {"data-original", "data-src", "data-lazy-src", "data-actualsrc"}) {
        auto v = trim(attribute(n, name));
        if (!v.empty())
            return v;
    }
    auto src = trim(attribute(n, "src"));
    auto set = trim(attribute(n, "srcset"));
    if (set.empty())
        set = trim(attribute(n, "data-srcset"));
    if (!set.empty() && (src.empty() || lower(src.substr(0, 5)) == "data:"))
        return set.substr(0, set.find_first_of(", \t"));
    if (n->parent && tag(n->parent) == "picture" && (src.empty() || lower(src.substr(0, 5)) == "data:")) {
        for (auto child : children(n->parent)) {
            if (tag(child) == "source") {
                auto candidate = trim(attribute(child, "srcset"));
                if (!candidate.empty())
                    return candidate.substr(0, candidate.find_first_of(", \t"));
            }
        }
    }
    return !src.empty() ? src : set.substr(0, set.find_first_of(", \t"));
}
Text base64(const Text &data) {
    static constexpr char chars[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    Text out;
    out.reserve(((data.size() + 2) / 3) * 4);
    for (size_t i = 0; i < data.size(); i += 3) {
        unsigned x = static_cast<unsigned char>(data[i]) << 16;
        if (i + 1 < data.size())
            x |= static_cast<unsigned char>(data[i + 1]) << 8;
        if (i + 2 < data.size())
            x |= static_cast<unsigned char>(data[i + 2]);
        out += chars[x >> 18];
        out += chars[(x >> 12) & 63];
        out += i + 1 < data.size() ? chars[(x >> 6) & 63] : '=';
        out += i + 2 < data.size() ? chars[x & 63] : '=';
    }
    return out;
}
static Text host(const Text &url) {
    auto s = url.find("://");
    if (s == Text::npos)
        return {};
    auto h = lower(url.substr(s + 3, url.find_first_of("/?#", s + 3) - (s + 3)));
    if (!h.empty() && h.front() == '[')
        return h.substr(0, h.find(']') + 1);
    return h.substr(0, h.find(':'));
}
static bool publicHost(const Text &h) {
    if (h.empty() || h.front() == '[' || h.find('.') == Text::npos || h.back() == '.')
        return false;
    for (const Text suffix : {".local", ".localhost", ".internal", ".lan"})
        if (h.size() >= suffix.size() && h.compare(h.size() - suffix.size(), suffix.size(), suffix) == 0)
            return false;
    // 跨站资源使用域名。IP 直连只在用户所选页面自己的来源内允许。
    return h.find_first_not_of("0123456789.") != Text::npos && h.find("localhost") == Text::npos;
}
} // namespace archive
using namespace archive;
int pb_archive_accepts_url(const char *doc, const char *resource) {
    Text base(doc), url(resource);
    if (absolute(base, url) != url ||
        (lower(base).compare(0, 8, "https://") == 0 && lower(url).compare(0, 8, "https://") != 0))
        return 0;
    auto origin = [](const Text &v) {
        auto s = v.find("://");
        return lower(v.substr(0, v.find_first_of("/?#", s + 3)));
    };
    return origin(base) == origin(url) || publicHost(host(url));
}
PBArchive::~PBArchive() {
    if (tree)
        gumbo_destroy_output(&options, tree);
}
static Text extension(const Text &m) {
    if (m == "image/jpeg")
        return "jpg";
    if (m == "image/svg+xml")
        return "svg";
    if (m == "image/x-icon" || m == "image/vnd.microsoft.icon")
        return "ico";
    if (m == "image/png" || m == "image/gif" || m == "image/webp" || m == "image/avif" || m == "image/bmp")
        return m.substr(6);
    return {};
}
// 正文图片直接计数。样式里的地址要等离线页面排版后，才能知道是否真的使用。
Text PBArchive::unavailable(const Text &dest, Kind kind, bool directImage, const Text &label, const Text &reason) {
    if (discovering)
        return {};
    auto [entry, inserted] = failureIDs.try_emplace(dest, failed.size());
    if (inserted)
        failed.push_back({dest, {}, {}, false, false});
    auto &failure = failed[entry->second];
    if (inserted || (directImage && !failure.direct)) {
        auto path = dest.substr(0, dest.find('?'));
        auto name = trim(label);
        if (name.empty()) name = path.substr(path.rfind('/') + 1);
        failure.name = kind == Kind::image ? "图片" : kind == Kind::css ? "样式表" : "样式资源";
        if (!name.empty()) failure.name += " · " + name;
        failure.reason = reason;
        failure.direct = directImage;
    }
    if (probePrefix.empty() || failure.direct)
        return {};
    auto id = std::to_string(entry->second);
    if (kind == Kind::css) {
        missingSheets.insert(entry->second);
        auto rule = ":root{--pb-" + probeNonce + "-" + id + ":url(" + probePrefix + id + ")}";
        return "data:text/css;base64," + base64(rule);
    }
    return probePrefix + id;
}
Text PBArchive::resource(const Text &origin, const Text &raw, Kind kind, bool directImage, const Text &label) {
    if (raw.empty())
        return {};
    if (raw[0] == '#')
        return raw;
    if (lower(raw.substr(0, 5)) == "data:") {
        auto sep = raw.find_first_of(";,");
        auto mime = lower(raw.substr(5, sep == Text::npos ? 0 : sep - 5));
        return !extension(mime).empty() || (kind == Kind::media && mime.compare(0, 5, "font/") == 0) ? raw
                                                                                                     : Text();
    }
    auto dest = absolute(origin, raw);
    if (dest.empty())
        return {};
    if (url.compare(0, 8, "https://") == 0 && dest.compare(0, 7, "http://") == 0)
        dest.replace(0, 4, "https");
    auto hash = dest.find('#');
    Text fragment = hash == Text::npos ? "" : dest.substr(hash);
    dest = dest.substr(0, hash);
    if (!pb_archive_accepts_url(url.c_str(), dest.c_str()))
        return unavailable(dest, kind, directImage, label, "资源地址受离线导出的访问策略限制");
    const auto key = std::make_pair(dest, kind);
    auto found = byURL.find(key);
    if (found == byURL.end()) {
        if (discovering && assets.size() < 160) {
            byURL[key] = assets.size();
            assets.push_back({dest, dest, "", "", kind, false, {}});
        }
        return unavailable(dest, kind, directImage, label, "超过每页 160 项资源的上限");
    }
    size_t i = found->second;
    if (discovering || !assets[i].available)
        return unavailable(dest, kind, directImage, label, assets[i].failure.empty() ? "未取得资源响应" : assets[i].failure);
    auto &a = assets[i];
    if (kind == Kind::css) {
        if (resolving.size() >= 8 || resolving.count(i))
            return {};
        auto cached = cssCache.find(i);
        if (cached != cssCache.end())
            return cached->second;
        resolving.insert(i);
        auto content = css(a.bytes, a.finalURL);
        resolving.erase(i);
        return cssCache[i] = "data:text/css;charset=utf-8;base64," + base64(content);
    }
    if (format == "md" && kind == Kind::image) {
        Text name = "image-" + std::to_string(i + 1) + "." + extension(a.mime);
        imageFiles[i] = name;
        return imageFolder + "/" + name;
    }
    return "data:" + a.mime + ";base64," + base64(a.bytes) + fragment;
}
static void discoverRoot(PBArchive &p, const Node *n, unsigned depth, int &best) {
    if (depth > 192 || n->type != GUMBO_NODE_ELEMENT)
        return;
    auto t = tag(n);
    // 首个 href 即使为空或恰好指向原文，也不能由后面的 base 接管相对资源地址。
    if (t == "base" && !p.baseChosen && gumbo_get_attribute(&n->v.element.attributes, "href")) {
        p.baseChosen = true;
        auto u = absolute(p.url, attribute(n, "href"));
        if (!u.empty())
            p.base = u;
    }
    auto cls = lower(attribute(n, "class"));
    auto id = lower(attribute(n, "id"));
    int score = 0;
    if (t == "body")
        score = 1;
    if (t == "main" || attribute(n, "role") == "main")
        score = 3;
    if (t == "article")
        score = 4;
    if (named("entry-content", cls) || named("post-content", cls) ||
        named("article-body", cls) || id == "article-content")
        score = 5;
    if (named("article-intro", cls) || id == "cnblogs_post_body" ||
        attribute(n, "itemprop") == "articleBody")
        score = 6;
    if (score > best) {
        best = score;
        p.content = n;
    }
    for (auto c : children(n))
        discoverRoot(p, c, depth + 1, best);
}
Text PBArchive::usageMarker() const {
    // 单独的本地标记既校验浏览器是否记录了请求，也记录当前媒体条件下启用的外部样式表。
    Text images = "url(" + probePrefix + "check)";
    for (auto id : missingSheets)
        images += ",var(--pb-" + probeNonce + "-" + std::to_string(id) + ",none)";
    return "<pb-archive-check style=\"all:initial!important;display:block!important;position:fixed!important;"
           "width:1px!important;height:1px!important;top:0!important;left:0!important;background-image:" +
           images + "!important\"></pb-archive-check>";
}

Text PBArchive::usageHeader() const {
    if (probeLayout == PB_WINDOWS_PRINT) {
        // Chromium 先排版屏幕再打印。仅在临时副本的屏幕阶段隐藏页面，打印时使用原文的 @page 和媒体查询。
        return "<style media=\"screen\">:root:not(#pb-" + probeNonce +
               "){display:none!important}</style>";
    }
    if (probeLayout == PB_WINDOWS_SCREEN)
        return {};
    return "<script nonce=\"" + probeNonce + "\">const prefix='" + probePrefix + "',limit=" +
           std::to_string(failed.size()) + R"JS(;
performance.setResourceTimingBufferSize(limit + 1024);
addEventListener('load', async () => {
  void document.body.offsetHeight;
  await document.fonts.ready;
  setTimeout(() => {
    const ids = new Set();
    let checked = false;
    for (const entry of performance.getEntriesByType('resource')) {
      if (!entry.name.startsWith(prefix)) continue;
      const id = entry.name.slice(prefix.length);
      if (id === 'check') checked = true;
      else if (/^\d+$/.test(id) && Number(id) < limit) ids.add(Number(id));
    }
    window.pbArchiveUsage = { checked, ids: [...ids] };
  }, 80);
});
</script>)JS";
}
Text PBArchive::document() {
    if (format == "md") {
        auto body = tree ? markdown(content) : input;
        return "# " + title + "\n\n来源：<" + url + ">\n\n" + trim(body) + "\n";
    }
    Text output = "<!doctype html>\n";
    if (tree)
        output += html(tree->root);
    else
        output += "<html><head><meta charset=\"utf-8\"></head><body><h1>" + escape(title) +
                  "</h1><pre style=\"white-space:pre-wrap\">" + escape(input) + "</pre></body></html>";
    auto head = output.find('>', output.find("<head"));
    if (head == Text::npos)
        throw std::runtime_error("缺少文档头");
    Text policy = "default-src 'none'; img-src data:";
    if (!probePrefix.empty())
        policy += " " + probePrefix;
    policy += "; font-src data:";
    if (!probePrefix.empty())
        policy += " " + probePrefix;
    if (!probePrefix.empty() && (probeLayout == PB_WEBKIT_SCREEN || probeLayout == PB_CHROMIUM_SCREEN))
        policy += "; script-src 'nonce-" + probeNonce + "'";
    policy += "; style-src 'unsafe-inline' data:; form-action 'none'; base-uri 'none'";
    Text header = "<meta charset=\"utf-8\"><meta http-equiv=\"Content-Security-Policy\" content=\"" + policy +
                  "\"><style>html{-webkit-print-color-adjust:exact;print-color-adjust:exact}</style>";
    if (!probePrefix.empty())
        header += usageHeader();
    output.insert(head + 1, header);
    auto end = output.rfind("</body>");
    if (end != Text::npos)
        output.insert(end, "<footer style=\"display:block;clear:both;font:12px "
                           "sans-serif;overflow-wrap:anywhere\">来源：<a href=\"" +
                               escape(url) + "\">" + escape(url) + "</a></footer>");
    if (!probePrefix.empty()) {
        auto endOfBody = output.rfind("</body>");
        if (endOfBody != Text::npos)
            output.insert(endOfBody, usageMarker());
    }
    return output;
}
PBArchive *pb_archive_new(const char *fmt, const char *title, const char *url, const char *body, size_t length,
                          int html) {
    try {
        auto p = std::make_unique<PBArchive>();
        p->format = fmt;
        p->title = title;
        p->url = url;
        p->base = url;
        p->input.assign(body, length);
        if (html) {
            p->options.max_errors = 0;
            p->tree = gumbo_parse_with_options(&p->options, p->input.data(), length);
            if (!p->tree)
                return nullptr;
            int best = 0;
            p->content = p->tree->root;
            discoverRoot(*p, p->tree->root, 0, best);
        } else
            p->meaningful = !trim(p->input).empty();
        p->document();
        if (!p->meaningful)
            return nullptr;
        return p.release();
    } catch (...) {
        return nullptr;
    }
}
void pb_archive_free(PBArchive *p) { delete p; }
size_t pb_archive_count(const PBArchive *p) { return p->assets.size(); }
const char *pb_archive_url(const PBArchive *p, size_t i) { return p->assets.at(i).url.c_str(); }
void pb_archive_fail(PBArchive *p, size_t i, const char *reason) {
    if (i < p->assets.size() && !p->assets[i].available)
        p->assets[i].failure = reason;
}
void pb_archive_fail_http(PBArchive *p, size_t i, int status) {
    const char *reason = status == 404 || status == 410 ? "资源不存在" :
                         status == 401 || status == 403 || status == 407 ? "访问受限" :
                         status == 429 ? "请求过于频繁" : status >= 500 ? "服务器出错" :
                         status >= 300 && status < 400 ? "未完成重定向" : "请求失败";
    pb_archive_fail(p, i, ("HTTP " + std::to_string(status) + " · " + reason).c_str());
}
void pb_archive_supply(PBArchive *p, size_t i, const char *finalURL, const char *mime, const char *data,
                       size_t size) {
    try {
        if (i >= p->assets.size())
            return;
        auto &a = p->assets[i];
        if (a.available)
            return;
        if (!size) return pb_archive_fail(p, i, "服务器返回空内容");
        if (size > 6 * 1024 * 1024) return pb_archive_fail(p, i, "资源超过 6 MB 限制");
        if (p->bytes + size > 32 * 1024 * 1024) return pb_archive_fail(p, i, "网页资源总量超过 32 MB 限制");
        if (!pb_archive_accepts_url(p->url.c_str(), finalURL)) return pb_archive_fail(p, i, "重定向地址受访问策略限制");
        Text type = lower(trim(Text(mime).substr(0, Text(mime).find(';'))));
        auto unsupported = [&] {
            a.failure = type.empty() ? "服务器未提供可识别的内容类型" : "不支持此资源的响应类型（" + type + "）";
        };
        if (a.kind == Kind::css && type != "text/css")
            return unsupported();
        if (a.kind != Kind::css && extension(type).empty()) {
            if (a.kind != Kind::media)
                return unsupported();
            if (size >= 4 && !memcmp(data, "wOF2", 4))
                type = "font/woff2";
            else if (size >= 4 && !memcmp(data, "wOFF", 4))
                type = "font/woff";
            else if (type.compare(0, 5, "font/") && type.compare(0, 18, "application/x-font") &&
                     type != "application/vnd.ms-fontobject")
                return unsupported();
        }
        a.finalURL = finalURL;
        a.mime = type;
        a.bytes.assign(data, size);
        a.available = true;
        p->bytes += size;
        // 发现新的资源时 vector 可能重新分配，所以在扫描前复制 CSS 及其重定向后的基址。
        if (a.kind == Kind::css) {
            auto source = a.bytes, base = a.finalURL;
            p->css(source, base);
        }
    } catch (...) {
    }
}
unsigned pb_archive_missing(const PBArchive *p) {
    return static_cast<unsigned>(std::count_if(p->failed.begin(), p->failed.end(),
                                               [](const auto &v) { return v.direct || v.used; }));
}
size_t pb_archive_reference_count(const PBArchive *p) { return p->failed.size(); }
void pb_archive_mark_used(PBArchive *p, size_t id) {
    if (id < p->failed.size()) p->failed[id].used = true;
}
int pb_archive_issue(const PBArchive *p, size_t id, PBResourceIssue *issue) {
    if (id >= p->failed.size()) return 0;
    const auto &f = p->failed[id];
    if (!f.direct && !f.used) return 0;
    *issue = {f.name.c_str(), f.url.c_str(), f.reason.c_str()};
    return 1;
}
const char *pb_archive_usage_prefix(const PBArchive *p) { return p->lastProbePrefix.c_str(); }
int pb_archive_needs_usage(const PBArchive *p) {
    return p->failed.size() > pb_archive_missing(p);
}
static char *copyPage(const Text &text) {
    if (text.size() > 64 * 1024 * 1024)
        return nullptr;
    auto copy = static_cast<char *>(std::malloc(text.size() + 1));
    if (copy)
        std::memcpy(copy, text.c_str(), text.size() + 1);
    return copy;
}
char *pb_archive_usage_document(PBArchive *p, PBUsageLayout layout) {
    char *result = nullptr;
    try {
        // Chromium 的 Fetch 禁止端口 1，失败也有资源计时记录；WebKit 使用应用内的 URL 处理器。
        p->probeLayout = layout;
        std::random_device random;
        p->probeNonce = std::to_string(random()) + std::to_string(random());
        p->probePrefix = (layout == PB_WEBKIT_SCREEN ? "pb-asset://missing/" : "https://127.0.0.1:1/") +
                         p->probeNonce + "/";
        p->missingSheets.clear();
        p->cssCache.clear();
        result = copyPage(p->document());
    } catch (...) {}
    p->lastProbePrefix.swap(p->probePrefix);
    p->probePrefix.clear();
    p->probeNonce.clear();
    p->cssCache.clear();
    return result;
}
char *pb_archive_finish(PBArchive *p, const char *directory, const char *folder) {
    std::filesystem::path side;
    bool created = false;
    try {
        p->discovering = false;
        p->imageFolder = folder;
        auto output = p->document();
        if (output.size() > 64 * 1024 * 1024)
            return nullptr;
        if (!p->imageFiles.empty()) {
#if defined(__cpp_char8_t)
            side = std::filesystem::path(reinterpret_cast<const char8_t *>(directory)) /
                   std::filesystem::path(reinterpret_cast<const char8_t *>(folder));
#else
            side = std::filesystem::u8path(directory) / std::filesystem::u8path(folder);
#endif
            if (!std::filesystem::create_directory(side))
                return nullptr;
            created = true;
            for (auto &pair : p->imageFiles) {
                auto &bytes = p->assets[pair.first].bytes;
                std::ofstream f(side / pair.second, std::ios::binary);
                f.write(bytes.data(), bytes.size());
                f.close();
                if (!f)
                    throw std::runtime_error("写入图片失败");
            }
        }
        auto copy = copyPage(output);
        if (!copy)
            throw std::bad_alloc();
        return copy;
    } catch (...) {
        if (created) {
            std::error_code ignored;
            std::filesystem::remove_all(side, ignored);
        }
        return nullptr;
    }
}
void pb_free_page(char *p) { std::free(p); }
const char *pb_http_status(int code) {
    if (code >= 200 && code < 300)
        return "可访问";
    if (code == 404 || code == 410)
        return "链接失效";
    if (code == 401 || code == 403 || code == 407)
        return "访问受限";
    if (code == 429)
        return "请求受限，请稍后再试";
    if (code >= 500)
        return "网站暂时出错";
    if (code >= 300 && code < 400)
        return "重定向未完成";
    return "请求未成功";
}
