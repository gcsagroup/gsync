#include "archive_internal.hpp"
#include <algorithm>
#include <cctype>
#include <stdexcept>

using namespace archive;
namespace {
Text escaped(const Text &v) {
    Text s;
    bool space = false;
    for (unsigned char c : v) {
        if (std::isspace(c)) {
            space = true;
            continue;
        }
        if (space) {
            s += ' ';
            space = false;
        }
        if (c == '<' || c == '>' || c == '&') {
            s += escape(Text(1, static_cast<char>(c)));
            continue;
        }
        if (Text("\\`*_[]|~").find(c) != Text::npos)
            s += '\\';
        s += static_cast<char>(c);
    }
    if (space)
        s += ' ';
    return s;
}
Text fence(const Text &value, size_t min) {
    size_t longest = 0, n = 0;
    for (char c : value) {
        if (c == '`')
            longest = std::max(longest, ++n);
        else
            n = 0;
    }
    return Text(std::max(min, longest + 1), '`');
}
void tableRows(const Node *n, std::vector<const Node *> &rows, unsigned depth = 0) {
    if (depth > 8)
        return;
    for (auto child : children(n)) {
        auto t = tag(child);
        if (t == "tr")
            rows.push_back(child);
        else if (t == "thead" || t == "tbody" || t == "tfoot")
            tableRows(child, rows, depth + 1);
    }
}
Text language(const Node *n) {
    auto cls = lower(attribute(n, "class"));
    for (auto prefix : {"language-", "lang-", "brush: "}) {
        auto pos = cls.find(prefix);
        if (pos != Text::npos) {
            auto start = pos + Text(prefix).size();
            return cls.substr(start,
                              cls.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789_+-", start) - start);
        }
    }
    return {};
}
} // namespace
Text PBArchive::markdown(const Node *n, unsigned depth) {
    if (!n || depth > 192)
        return {};
    if (n->type == GUMBO_NODE_TEXT || n->type == GUMBO_NODE_WHITESPACE) {
        Text text = n->v.text.text;
        if (!trim(text).empty())
            meaningful = true;
        return escaped(text);
    }
    if (n->type != GUMBO_NODE_ELEMENT)
        return {};
    auto t = tag(n);
    if (Text(" head script style template iframe form svg nav header footer aside noscript button ")
                .find(" " + t + " ") != Text::npos ||
        gumbo_get_attribute(&n->v.element.attributes, "hidden"))
        return {};
    // 部分教程用高亮 span 和换行标签表示代码，正文里没有 pre 元素。
    auto cls = " " + lower(attribute(n, "class")) + " ";
    bool highlighted =
        t == "div" && (cls.find(" example_code ") != Text::npos || cls.find(" hl-main ") != Text::npos);
    if (t == "pre" || t == "code" || highlighted) {
        auto raw = rawText(n);
        if (raw.empty())
            return {};
        meaningful = true;
        auto mark = fence(raw, t == "code" ? 1 : 3);
        if (t == "code") {
            auto pad = (raw.front() == '`' || raw.back() == '`') ? " " : "";
            return mark + pad + raw + pad + mark;
        }
        auto lang = language(n);
        if (highlighted) {
            if (!raw.empty() && raw.front() == '\n')
                raw.erase(0, 1);
            if (raw.empty())
                return {};
            if (lang.empty() && !trim(raw).empty() && trim(raw).front() == '<')
                lang = "html";
        }
        if (lang.empty())
            for (auto c : children(n))
                if (tag(c) == "code")
                    lang = language(c);
        return "\n\n" + mark + lang + "\n" + raw + (raw.back() == '\n' ? "" : "\n") + mark + "\n\n";
    }
    if (t == "img") {
        auto alt = escaped(attribute(n, "alt"));
        auto dest = resource(base, imageSource(n), Kind::image, true, attribute(n, "alt"));
        meaningful = true;
        return dest.empty() ? alt : "![" + alt + "](<" + dest + ">)";
    }
    if (t == "br")
        return "  \n";
    if (t == "hr")
        return "\n\n---\n\n";
    if (t == "table") {
        std::vector<const Node *> rows;
        tableRows(n, rows);
        std::vector<std::vector<Text>> cells;
        size_t width = 0;
        for (auto row : rows) {
            std::vector<Text> line;
            for (auto cell : children(row))
                if (tag(cell) == "th" || tag(cell) == "td") {
                    auto value = trim(markdown(cell, depth + 1));
                    size_t p = 0;
                    while ((p = value.find('\n', p)) != Text::npos) {
                        value.replace(p, 1, "<br>");
                        p += 4;
                    }
                    // 管道表格里的代码跨度同样需要转义列分隔符。
                    for (size_t j = 0; j < value.size(); j++)
                        if (value[j] == '|' && (j == 0 || value[j - 1] != '\\')) {
                            value.insert(j, "\\");
                            ++j;
                        }
                    line.push_back(value);
                    if (line.size() > 128)
                        throw std::length_error("表格过宽");
                }
            if (!line.empty()) {
                width = std::max(width, line.size());
                cells.push_back(std::move(line));
            }
        }
        if (cells.empty())
            return {};
        Text out = "\n\n";
        for (size_t r = 0; r < cells.size(); r++) {
            cells[r].resize(width);
            out += "|";
            for (auto &cell : cells[r])
                out += " " + cell + " |";
            out += "\n";
            if (r == 0) {
                out += "|";
                for (size_t i = 0; i < width; i++)
                    out += " --- |";
                out += "\n";
            }
        }
        return out + "\n";
    }
    if (t == "ol" || t == "ul") {
        Text list = "\n";
        int number = 1;
        if (t == "ol") {
            auto start = attribute(n, "start");
            if (!start.empty())
                try {
                    number = std::stoi(start);
                } catch (...) {
                }
        }
        for (auto c : children(n))
            if (tag(c) == "li") {
                auto item = trim(markdown(c, depth + 1));
                Text marker = t == "ol" ? std::to_string(number) + ". " : "- ";
                if (number < 2147483647)
                    ++number;
                Text indent(marker.size(), ' ');
                size_t offset = 0;
                while ((offset = item.find('\n', offset)) != Text::npos) {
                    item.insert(++offset, indent);
                    offset += indent.size();
                }
                list += marker + item + "\n";
            }
        return list + "\n";
    }
    Text body;
    for (auto c : children(n)) {
        body += markdown(c, depth + 1);
        if (body.size() > 32 * 1024 * 1024)
            throw std::length_error("正文过大");
    }
    if (t.size() == 2 && t[0] == 'h' && t[1] >= '1' && t[1] <= '6')
        return "\n\n" + Text(t[1] - '0', '#') + " " + trim(body) + "\n\n";
    if (t == "a") {
        auto link = absolute(base, attribute(n, "href"));
        return link.empty() || trim(body).empty() ? body : "[" + trim(body) + "](<" + link + ">)";
    }
    if (t == "b" || t == "strong")
        return "**" + trim(body) + "**";
    if (t == "i" || t == "em")
        return "*" + trim(body) + "*";
    if (t == "blockquote") {
        auto v = trim(body);
        size_t off = 0;
        while ((off = v.find('\n', off)) != Text::npos) {
            v.insert(++off, "> ");
            off += 2;
        }
        return "\n\n> " + v + "\n\n";
    }
    if (t == "p" || t == "div" || t == "section" || t == "article" || t == "figure")
        return "\n\n" + trim(body) + "\n\n";
    return body;
}
