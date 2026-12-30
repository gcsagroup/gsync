#pragma once
// 仅供共享阅读器内部使用。分词、资源发现和导出均在同一份文档快照上执行。
#include "gumbo/gumbo.h"
#include "include/bookmark_reader.h"
#include <map>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace archive {
using Node = GumboNode;
using Text = std::string;
// HTML 的 rel 和 class 按五种 ASCII 空白拆为完整词。调用方按属性规则决定是否先转小写。
inline bool named(std::string_view word, std::string_view list) {
    constexpr std::string_view spaces = " \t\n\r\f";
    for (auto start = list.find_first_not_of(spaces); start != list.npos;) {
        const auto end = list.find_first_of(spaces, start);
        if (list.substr(start, end - start) == word) return true;
        if (end == list.npos) break;
        start = list.find_first_not_of(spaces, end);
    }
    return false;
}
Text lower(Text value);
Text trim(const Text &value);
Text escape(const Text &value);
Text absolute(const Text &base, Text link);
Text attribute(const Node *node, const char *key);
Text tag(const Node *node);
Text rawText(const Node *node, unsigned depth = 0);
std::vector<const Node *> children(const Node *node);
Text imageSource(const Node *node);
Text base64(const Text &bytes);
enum class Kind { image, css, media };
struct Asset {
    Text url, finalURL, mime, bytes;
    Kind kind;
    bool available = false;
    Text failure;
};
} // namespace archive
struct PBArchive {
    using Text = archive::Text;
    using Node = archive::Node;
    using Kind = archive::Kind;
    Text format, title, url, base, input, imageFolder;
    GumboOptions options = kGumboDefaultOptions;
    GumboOutput *tree = nullptr;
    const Node *content = nullptr;
    std::vector<archive::Asset> assets;
    std::map<std::pair<Text, Kind>, size_t> byURL;
    std::map<size_t, Text> imageFiles;
    std::set<size_t> resolving;
    std::map<size_t, Text> cssCache;
    size_t bytes = 0;
    bool discovering = true, meaningful = false, baseChosen = false;
    struct FailedReference {
        Text url, name, reason;
        bool direct, used;
    };
    std::vector<FailedReference> failed;
    std::map<Text, size_t> failureIDs;
    Text probePrefix, probeNonce, lastProbePrefix;
    PBUsageLayout probeLayout = PB_WEBKIT_SCREEN;
    std::set<size_t> missingSheets;
    Text usageHeader() const;
    Text usageMarker() const;
    Text unavailable(const Text &url, Kind kind, bool directImage, const Text &label, const Text &reason);
    ~PBArchive();
    Text resource(const Text &baseURL, const Text &raw, Kind kind, bool directImage = false, const Text &label = {});
    Text css(const Text &source, const Text &baseURL);
    Text html(const Node *node, unsigned depth = 0);
    Text markdown(const Node *node, unsigned depth = 0);
    Text document();
};
