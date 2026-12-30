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

}

// 每个 CTest 用例单独报告失败，避免前一项中断其余契约的验证。
int main(int argc, char** argv) {
    if (argc != 2) return 2;
    try {
        const std::string_view contract(argv[1]);
        if (contract=="lookup") checkLookup();
        else return 2;
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
