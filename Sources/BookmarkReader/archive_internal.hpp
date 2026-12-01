#pragma once
#include "gumbo/gumbo.h"
#include "include/bookmark_reader.h"
#include <map>
#include <set>
#include <string>
#include <vector>

namespace archive {
using Node = GumboNode;
using Text = std::string;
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
    bool discovering = true, meaningful = false;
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
