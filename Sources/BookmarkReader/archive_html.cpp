#include "archive_internal.hpp"
#include <algorithm>
#include <cctype>
#include <stdexcept>

using namespace archive;
namespace {
bool member(const Text &word, const char *words) { return Text(words).find(" " + word + " ") != Text::npos; }
bool startsAt(const Text &s, size_t pos, const char *needle) {
    for (size_t i = 0; needle[i]; ++i)
        if (pos + i >= s.size() || std::tolower(static_cast<unsigned char>(s[pos + i])) != needle[i])
            return false;
    return true;
}
void spaces(const Text &s, size_t &i) {
    while (i < s.size() && std::isspace(static_cast<unsigned char>(s[i])))
        ++i;
}
Text cssValue(const Text &s, size_t &pos, bool parenthesis) {
    spaces(s, pos);
    char quote = 0;
    if (pos < s.size() && (s[pos] == '"' || s[pos] == 39))
        quote = s[pos++];
    Text value;
    while (pos < s.size()) {
        char c = s[pos];
        if ((quote && c == quote) || (!quote && c == ')'))
            break;
        if (c == '\\' && pos + 1 < s.size()) {
            ++pos;
            c = s[pos];
        }
        value += c;
        ++pos;
    }
    if (quote && pos < s.size())
        ++pos;
    if (parenthesis) {
        spaces(s, pos);
        if (pos < s.size() && s[pos] == ')')
            ++pos;
    }
    return trim(value);
}
Text safeStyle(Text s) {
    size_t pos = 0;
    while ((pos = s.find('<', pos)) != Text::npos) {
        s.replace(pos, 1, "\\3c ");
        pos += 4;
    }
    return s;
}
} // namespace
Text PBArchive::css(const Text &s, const Text &baseURL) {
    Text out;
    for (size_t i = 0; i < s.size();) {
        if (s.compare(i, 2, "/*") == 0) {
            auto end = s.find("*/", i + 2);
            i = end == Text::npos ? s.size() : end + 2;
            out += ' ';
            continue;
        }
        if (s[i] == '"' || s[i] == 39) {
            auto start = i++;
            char q = s[start];
            while (i < s.size()) {
                char c = s[i++];
                if (c == '\\' && i < s.size())
                    ++i;
                else if (c == q)
                    break;
            }
            out.append(s, start, i - start);
            continue;
        }
        bool imported =
            startsAt(s, i, "@import") && i + 7 < s.size() && !std::isalnum(static_cast<unsigned char>(s[i + 7]));
        size_t next = i;
        if (imported) {
            next += 7;
            spaces(s, next);
        }
        bool function = startsAt(s, next, "url(");
        if (function || (imported && next < s.size() && (s[next] == '"' || s[next] == 39))) {
            if (function)
                next += 4;
            auto original = cssValue(s, next, function);
            auto value = resource(baseURL, original, imported ? Kind::css : Kind::media);
            out += (imported ? "@import url(\"" : "url(\"") + value + "\")";
            i = next;
        } else
            out += s[i++];
        if (out.size() > 48 * 1024 * 1024)
            throw std::length_error("样式表过大");
    }
    return out;
}
Text PBArchive::html(const Node *n, unsigned depth) {
    if (!n || depth > 192)
        return {};
    if (n->type == GUMBO_NODE_TEXT || n->type == GUMBO_NODE_WHITESPACE || n->type == GUMBO_NODE_CDATA) {
        Text value = n->v.text.text;
        if (!trim(value).empty())
            meaningful = true;
        return escape(value);
    }
    if (n->type != GUMBO_NODE_ELEMENT)
        return {};
    auto t = tag(n);
    if (t.empty() || member(t, " script iframe frame frameset object embed template base meta noscript canvas "
                               "audio video track source param portal "))
        return {};
    if (t == "title")
        return "<title>" + escape(rawText(n)) + "</title>";
    bool svg = n->v.element.tag_namespace == GUMBO_NAMESPACE_SVG;
    if (svg && !member(t, " svg g path rect circle ellipse line polyline polygon text tspan defs lineargradient "
                          "radialgradient stop clippath mask pattern symbol use title desc "))
        return {};
    if (!svg && n->v.element.tag_namespace != GUMBO_NAMESPACE_HTML)
        return {};
    if (t == "link") {
        if (!member("stylesheet", (" " + lower(attribute(n, "rel")) + " ").c_str()) ||
            gumbo_get_attribute(&n->v.element.attributes, "disabled"))
            return {};
        auto data = resource(base, attribute(n, "href"), Kind::css);
        if (data.empty())
            return {};
        return "<link rel=\"stylesheet\" media=\"" + escape(attribute(n, "media")) + "\" href=\"" + escape(data) +
               "\">";
    }
    if (t == "style")
        return "<style media=\"" + escape(attribute(n, "media")) + "\">" + safeStyle(css(rawText(n), base)) +
               "</style>";
    bool image = t == "img";
    if (image || svg)
        meaningful = true;
    if (t == "form")
        t = "div";
    if (t == "picture")
        t = "span";
    if (t == "lineargradient")
        t = "linearGradient";
    if (t == "radialgradient")
        t = "radialGradient";
    if (t == "clippath")
        t = "clipPath";
    Text out = "<" + t;
    auto &attrs = n->v.element.attributes;
    for (unsigned i = 0; i < attrs.length; i++) {
        auto a = static_cast<const GumboAttribute *>(attrs.data[i]);
        Text key = lower(a->name), value = a->value;
        if (key == "style")
            value = css(value, base);
        else if (key == "href" && t == "a") {
            if (value.empty() || value[0] != '#')
                value = absolute(base, value);
            if (value.empty())
                continue;
        } else if (key == "href" && svg && t == "use" && !value.empty() && value[0] == '#') {
            key = "href";
        } else if (key == "background") {
            value = resource(base, value, Kind::image);
            if (value.empty())
                continue;
        } else if (key == "value" && t != "option" && t != "li")
            continue;
        else if (svg &&
                 member(key, " viewbox preserveaspectratio gradientunits gradienttransform offset stop-color "
                             "stop-opacity d x y x1 x2 y1 y2 cx cy r rx ry points transform fill fill-opacity "
                             "stroke stroke-width stroke-linecap stroke-linejoin stroke-opacity fill-rule "
                             "clip-rule clip-path opacity text-anchor font-family font-size ")) {
            if (key == "viewbox")
                key = "viewBox";
            if (key == "preserveaspectratio")
                key = "preserveAspectRatio";
            if (key == "gradientunits")
                key = "gradientUnits";
            if (key == "gradienttransform")
                key = "gradientTransform";
        } else if (!member(key, " class id lang dir title alt width height colspan rowspan scope span align "
                                "valign bgcolor border cellspacing cellpadding color face size type start "
                                "reversed value open hidden role disabled checked selected datetime ") &&
                   key.compare(0, 5, "aria-") != 0 && key.compare(0, 5, "data-") != 0)
            continue;
        if (key.compare(0, 5, "data-") == 0 &&
            (key.find("src") != Text::npos || key.find("original") != Text::npos))
            continue;
        if (key.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_:.") !=
            Text::npos)
            continue;
        out += " " + key + "=\"" + escape(value) + "\"";
    }
    if (image) {
        auto data = resource(base, imageSource(n), Kind::image, true, attribute(n, "alt"));
        if (!data.empty())
            out += " src=\"" + escape(data) + "\"";
    }
    out += ">";
    if (member(t, " area br col hr img input link wbr "))
        return out;
    for (auto c : children(n)) {
        out += html(c, depth + 1);
        if (out.size() > 64 * 1024 * 1024)
            throw std::length_error("文档过大");
    }
    return out + "</" + t + ">";
}
