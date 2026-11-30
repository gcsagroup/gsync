#include "include/bookmark_reader.h"
#include "gumbo/gumbo.h"
#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <cctype>
#include <memory>
#include <string>
#include <stdexcept>
#include <vector>

namespace {
struct Link { size_t from, to; std::string url; };
struct Block { GumboTag tag; std::string text; std::vector<Link> links; };

// 只给离线文档留下可手动打开的网页链接。相对地址依最终响应地址解析。
std::string destination(const std::string &base, std::string href) {
    if (href.empty() || href.size() > 8192 || base.size() > 8192) return {};
    for (unsigned char c : href) if (c <= 32 || c == 127 || c == '<' || c == '>' || c == '\\') return {};
    auto scheme = base.find("://");
    if (scheme == std::string::npos) return {};
    auto endHost = base.find_first_of("/?#", scheme + 3);
    auto root = base.substr(0, endHost);
    auto path = base.substr(0, base.find_first_of("?#"));
    if (href.compare(0, 2, "//") == 0) href = base.substr(0, scheme + 1) + href;
    else if (href.front() == '/') href = root + href;
    else if (href.front() == '?') href = path + href;
    else if (href.front() == '#') href = base.substr(0, base.find('#')) + href;
    else {
        auto split = href.find_first_of(":/?#");
        if (split == std::string::npos || href[split] != ':')
            href = (path == root ? root + "/" : path.substr(0, path.rfind('/') + 1)) + href;
    }
    auto separator = href.find("://");
    if (separator == std::string::npos) return {};
    auto protocol = href.substr(0, separator);
    std::transform(protocol.begin(), protocol.end(), protocol.begin(), [](unsigned char c) { return std::tolower(c); });
    if (protocol != "http" && protocol != "https") return {};
    auto end = href.find_first_of("/?#", separator + 3);
    auto authority = href.substr(separator + 3, end == std::string::npos ? end : end - separator - 3);
    return authority.empty() || authority.find('@') != std::string::npos ? std::string() : href;
}

bool ignored(GumboTag tag) {
    switch (tag) {
    case GUMBO_TAG_HEAD: case GUMBO_TAG_SCRIPT: case GUMBO_TAG_STYLE: case GUMBO_TAG_TEMPLATE:
    case GUMBO_TAG_NOSCRIPT: case GUMBO_TAG_IFRAME: case GUMBO_TAG_FORM: case GUMBO_TAG_OBJECT:
    case GUMBO_TAG_SVG: case GUMBO_TAG_CANVAS: return true;
    default: return false;
    }
}

bool block(GumboTag tag) {
    switch (tag) {
    case GUMBO_TAG_H1: case GUMBO_TAG_H2: case GUMBO_TAG_H3: case GUMBO_TAG_H4:
    case GUMBO_TAG_H5: case GUMBO_TAG_H6: case GUMBO_TAG_P: case GUMBO_TAG_LI:
    case GUMBO_TAG_DIV: case GUMBO_TAG_PRE: case GUMBO_TAG_BR: case GUMBO_TAG_HR:
    case GUMBO_TAG_TR: case GUMBO_TAG_SECTION: case GUMBO_TAG_BLOCKQUOTE: return true;
    default: return false;
    }
}

class Reader {
public:
    explicit Reader(const char *address) : base(address) {}
    std::vector<Block> blocks;
    void finish() {
        if (!line.empty()) blocks.push_back({style, std::move(line), std::move(links)});
        line.clear(); links.clear();
        space = false;
    }
    void visit(const GumboNode *node, unsigned depth) {
        if (depth > 256) return;
        if (node->type == GUMBO_NODE_TEXT || node->type == GUMBO_NODE_WHITESPACE) {
            auto start = line.size();
            for (const unsigned char *p = (const unsigned char *)node->v.text.text; *p; ++p) {
                if (*p <= 32) { space = true; continue; }
                if (space && !line.empty()) line += ' ';
                space = false;
                line += static_cast<char>(*p);
            }
            if (!activeLink.empty() && line.size() > start) {
                if (!links.empty() && links.back().to == start && links.back().url == activeLink) links.back().to = line.size();
                else {
                    linkBytes += activeLink.size();
                    if (linkBytes > 8 * 1024 * 1024) throw std::length_error("网页链接过多");
                    links.push_back({start, line.size(), activeLink});
                }
            }
            return;
        }
        if (node->type != GUMBO_NODE_ELEMENT) return;
        const auto &element = node->v.element;
        auto tag = element.tag;
        if (ignored(tag) || element.tag_namespace != GUMBO_NAMESPACE_HTML ||
            gumbo_get_attribute(&element.attributes, "hidden")) return;
        std::string previousLink;
        if (tag == GUMBO_TAG_A) {
            previousLink.swap(activeLink);
            auto attr = gumbo_get_attribute(&element.attributes, "href");
            if (attr) activeLink = destination(base, attr->value);
        }
        const auto oldStyle = style;
        if (block(tag)) { finish(); style = tag; }
        if (tag == GUMBO_TAG_TD || tag == GUMBO_TAG_TH) space = true;
        for (unsigned i = 0; i < element.children.length; ++i)
            visit(static_cast<const GumboNode *>(element.children.data[i]), depth + 1);
        if (block(tag)) { finish(); style = oldStyle; }
        if (tag == GUMBO_TAG_A) activeLink.swap(previousLink);
    }
private:
    std::string base, line, activeLink;
    std::vector<Link> links;
    size_t linkBytes = 0;
    bool space = false;
    GumboTag style = GUMBO_TAG_P;
};

std::string escape(const std::string &text, bool html) {
    std::string result;
    for (char c : text) {
        if (c == '&') result += "&amp;";
        else if (c == '<') result += "&lt;";
        else if (c == '>') result += "&gt;";
        else if (html && c == '"') result += "&quot;";
        else {
            if (!html && (c == '\\' || c == 96 || (c && std::strchr("*_{}[]()#+-.!|~", c)))) result += '\\';
            result += c;
        }
    }
    return result;
}

std::string inlineText(const Block &part, bool html, bool markdown) {
    if (!html && !markdown) return part.text;
    std::string result;
    size_t cursor = 0;
    for (const auto &link : part.links) {
        result += escape(part.text.substr(cursor, link.from - cursor), html);
        auto label = escape(part.text.substr(link.from, link.to - link.from), html);
        auto address = escape(link.url, true);
        result += html ? "<a href=\"" + address + "\">" + label + "</a>" : "[" + label + "](<" + address + ">)";
        cursor = link.to;
    }
    return result + escape(part.text.substr(cursor), html);
}

int heading(GumboTag tag) {
    switch (tag) {
    case GUMBO_TAG_H1: return 1; case GUMBO_TAG_H2: return 2; case GUMBO_TAG_H3: return 3;
    case GUMBO_TAG_H4: return 4; case GUMBO_TAG_H5: return 5; case GUMBO_TAG_H6: return 6;
    default: return 0;
    }
}
}

char *pb_read_page(const char *format, const char *title, const char *url,
                   const char *body, size_t length, int html) {
    try {
        Reader reader(url);
        if (html) {
            auto options = kGumboDefaultOptions;
            options.max_errors = 0;
            auto release = [&](GumboOutput *p) { gumbo_destroy_output(&options, p); };
            std::unique_ptr<GumboOutput, decltype(release)> tree(gumbo_parse_with_options(&options, body, length), release);
            if (!tree) return nullptr;
            reader.visit(tree->root, 0);
            reader.finish();
        } else {
            std::string input(body, length);
            size_t start = 0;
            while (start < input.size()) {
                auto end = input.find('\n', start);
                auto paragraph = input.substr(start, end == std::string::npos ? end : end - start);
                if (!paragraph.empty() && paragraph.back() == '\r') paragraph.pop_back();
                if (paragraph.find_first_not_of(" \t\r") != std::string::npos)
                    reader.blocks.push_back({GUMBO_TAG_P, std::move(paragraph), {}});
                if (end == std::string::npos) break;
                start = end + 1;
            }
        }
        if (reader.blocks.empty()) return nullptr;
        const bool asHTML = !std::strcmp(format, "html"), asMD = !std::strcmp(format, "md");
        const std::string name = title[0] ? title : url;
        std::string out;
        if (asHTML) {
            out = "<!doctype html><html><head><meta charset=\"utf-8\"><meta name=\"viewport\" content=\"width=device-width,initial-scale=1\"><title>" +
                escape(name, true) + "</title></head><body><article><h1>" + escape(name, true) +
                "</h1><p>来源：<a href=\"" + escape(url, true) + "\">" + escape(url, true) + "</a></p>\n";
        } else if (asMD) {
            out = "# " + escape(name, false) + "\n\n来源：<" + escape(url, true) + ">\n\n";
        } else out = name + "\n来源：" + url + "\n\n";
        for (const auto &part : reader.blocks) {
            auto level = heading(part.tag);
            bool bullet = part.tag == GUMBO_TAG_LI;
            if (out.size() > 8 * 1024 * 1024) return nullptr;
            auto content = inlineText(part, asHTML, asMD);
            if (asHTML) {
                std::string tag = level ? "h" + std::to_string(level) : "p";
                out += "<" + tag + ">" + (bullet ? "• " : "") + content + "</" + tag + ">\n";
            } else {
                if (asMD && level) out += std::string(level, '#') + " ";
                if (bullet) out += asMD ? "- " : "• ";
                out += content + "\n\n";
            }
        }
        if (asHTML) out += "</article></body></html>\n";
        auto *copy = static_cast<char *>(std::malloc(out.size() + 1));
        if (copy) std::memcpy(copy, out.c_str(), out.size() + 1);
        return copy;
    } catch (...) { return nullptr; }
}
void pb_free_page(char *page) { std::free(page); }

const char *pb_http_status(int status) {
    if (status >= 200 && status < 300) return "可访问";
    if (status == 404 || status == 410) return "链接失效";
    if (status == 401 || status == 403 || status == 407) return "访问受限";
    if (status == 429) return "请求受限，请稍后再试";
    if (status >= 500) return "网站暂时出错";
    if (status >= 300 && status < 400) return "重定向未完成";
    return "请求未成功";
}
