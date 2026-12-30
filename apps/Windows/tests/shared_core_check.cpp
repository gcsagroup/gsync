// 以合成数据直接验证跨端 C++ 逻辑。每项可独立运行，不访问外部网站或已保存的保险库。
#include "remote_lookup.hpp"
#include "bookmark_reader.h"
#include <iostream>
#include <memory>

namespace {
using namespace pb;
using Output = std::unique_ptr<char, decltype(&pb_free_page)>;

void check(bool ok, const char* reason) {
    if (!ok) throw std::runtime_error(reason);
}

// 以与 Java 测试相同的顺序插入 51 行，跨越分裂点并核对实际读取和持久化的块数。
void checkLookup() {
    Json roots = Json::object();
    std::map<std::string, Json> blocks;
    int reads = 0;
    auto load = [&](const std::string& ref, const std::string& kind) {
        ++reads;
        return blocks.at(kind + ref);
    };
    auto save = [&](const Json& value, const std::string& kind) {
        auto ref = "block" + std::to_string(blocks.size());
        blocks.emplace(kind + ref, value);
        return ref;
    };
    auto row = [](int i) { return Json{{"order",i},{"id","row"+std::to_string(i)}}; };
    const std::string id = "abcdef";
    RemoteLookup first(roots, load, save);
    for (int i=-25; i<=25; ++i) first.change(id, row(i), false);
    check(first.query(id, {}, 60).size()==51 && reads==0, "分裂的暂存页无法回读");
    first.flush();
    const auto written = blocks.size();
    first.flush();
    RemoteLookup next(roots, load, save);
    check(next.query(id, {}, 0).empty() && reads==0, "零条请求读取了远端页");
    const auto result = next.query(id, {24, "row24"}, 1);
    check(result.size()==1 && result.front()==row(25) && reads==3, "游标没有直接定位到末页");
    next.flush();
    check(blocks.size()==written, "只读操作产生了远端写入");
    for (int i=-25; i<=-2; ++i) next.change(id, row(i), true);
    check(next.query(id, {}, 1).at(0)==row(-1), "删除首个下界后跳过了新首页");
    for (int i=-1; i<=25; ++i) next.change(id, row(i), true);
    next.flush();
    check(roots.empty(), "删除末行后残留空分片");
}

// 分页标记与正文提取使用相同的 HTML 分词。相邻文章不能自动加入本次阅读范围。
void checkReading() {
    auto page = [](const std::string& links) {
        const auto input = "<article><p>正文包含足够核对的文字。</p>" + links + "</article>";
        Output result(pb_ai_page("https://example.org/start", input.data(), input.size(), 1), pb_free_page);
        check(bool(result), "正文解析失败");
        return Json::parse(result.get());
    };
    auto next = page("<a rel='nofollow\tNext' href='/two'>分页占位</a><a aria-label='上一页'></a>");
    check(next.at("next")=="https://example.org/two" && next.at("previous")==true &&
          next.at("text").get<std::string>().find("分页占位")==std::string::npos, "分页标记与正文不一致");
    auto related = page("<a rel='next' aria-label='下一篇' href='/other'></a>"
                        "<a rel='prev' aria-label='Previous article' href='/old'></a>"
                        "<button class='btn\tdisabled'>下一页</button>");
    check(related.at("reason")=="" && related.at("next")=="" && related.at("previous")==false,
          "相邻文章或不可用按钮被当作翻页");
    auto blocked = page("<a rel='next' href='https://other.example.org/two'>Next</a>");
    check(blocked.at("text")=="" && blocked.at("next")=="" && blocked.at("reason")!="", "跨站分页被接受");
}

}

// 每个 CTest 用例单独报告失败，避免前一项中断其余契约的验证。
int main(int argc, char** argv) {
    if (argc != 2) return 2;
    try {
        const std::string_view contract(argv[1]);
        if (contract=="lookup") checkLookup();
        else if (contract=="reading") checkReading();
        else return 2;
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
