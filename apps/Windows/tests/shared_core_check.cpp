// 以合成数据直接验证跨端 C++ 逻辑。每项可独立运行，不访问外部网站或已保存的保险库。
#include "remote_lookup.hpp"
#include "vault_wire.hpp"
#include "vault_sync.hpp"
#include "web_body.hpp"
#include "dav_directory.hpp"
#include "vault.hpp"
#include "bookmark_reader.h"
#include <iostream>
#include <memory>

namespace {
using namespace pb;
using Output = std::unique_ptr<char, decltype(&pb_free_page)>;

void check(bool ok, const char* reason) {
    if (!ok) throw std::runtime_error(reason);
}

// 只有目录自身的响应能证明空目录。锁所有者等嵌套地址不参与旧库对象枚举。
void checkDavListing() {
    auto parse = [](std::string rows, bool empty = true) {
        auto xml = "<multistatus xmlns='DAV:'>" + rows + "</multistatus>";
        return parseDavDirectory(Bytes(xml.begin(), xml.end()), empty, [](const std::wstring& href) {
            return href.starts_with(L"/dav/") ? std::optional(utf8(href.substr(5))) : std::nullopt;
        });
    };
    const std::string self = "<response><href>/dav/</href><propstat><prop><owner>"
        "<href>/elsewhere</href></owner></prop><status>HTTP/1.1 404 Missing</status></propstat></response>";
    const std::string item = "<response><href><![CDATA[/dav/space.gsync]]></href></response>";
    check(parse(self).empty(), "属性内的链接被当作目录项");
    check(parse(self + item, false) == std::set<std::string>{"space.gsync"}, "目录项未正确枚举");
    for (const auto& rows : std::vector<std::string>{"", item, self + item, self + "<response/>",
             self + "<response><href/></response>", self + "<response><propstat/></response>",
             self + "<response><href>/dav/</href><href>/dav/</href></response>",
             "<response><href>/dav/</href><status>HTTP/1.1 403 Forbidden</status></response>",
             "<response><href>/dav/</href>", "<response><href><a>/dav/</a></href></response>"}) {
        try { parse(rows); } catch (const Fault&) { continue; }
        throw std::runtime_error("无法证明目录为空时允许了建库");
    }
}

// 模拟分段到达的 WinHTTP 正文。短读、超额和异常退出均不能将额度退回后续资源。
void checkWebBody() {
    size_t remaining = 9, consumed = 0;
    const WebBodyLimit budget{6, "单文件超限", &remaining};
    auto fetch = [&](std::wstring_view length, std::string_view body) {
        return readWebBody(budget, length, [&](char* dest, size_t size) {
            const auto count = std::min({body.size(), size, size_t{2}});
            body.copy(dest, count);
            body.remove_prefix(count);
            consumed += count;
            return count;
        });
    };
    auto reject = [&](std::wstring_view length, std::string_view body) {
        try { fetch(length, body); } catch (const Fault&) { return; }
        throw std::runtime_error("接受了无效的响应长度");
    };
    reject(L"999999999999999999999999", "x");
    reject(L"4x", "1234");
    check(consumed == 0, "长度无效仍读取正文");
    check(fetch(L"004", "1234") == "1234" && remaining == 5, "有效的十进制长度被拒绝");
    reject(L"6", "123456");
    check(consumed == 4, "剩余额度不足仍读取正文");
    reject(L"4", "12");
    check(remaining == 3, "短读未计入总量");
    reject(L"", "123456");
    check(remaining == 0 && consumed == 10, "未知长度读取超过一个探测字节");
    remaining = 3;
    check(fetch(L"", "abc") == "abc" && !remaining, "恰好用完预算时丢失内容");
}

// 本地与远端都允许乱序分支，但不得在条目不一致、父链损坏或时钟溢出时开始传输。
void checkSync() {
    const Json root={{"id","a"},{"item",{{"id","book"}}},{"time",{{"milliseconds",1},{"counter",0}}},
                     {"deviceID","device"},{"parents",Json::array()}};
    auto child=root;
    child["id"]="b";
    child["parents"]={"a"};
    auto merged=child;
    merged["id"]="c";
    merged["parents"]={"a","b"};
    std::vector<Json> rows{merged,root,child}, empty;
    check(sync::checkedHistory("book","c",rows).at("b")==&rows[2],"逆序历史索引错误");
    check(sync::checkedHistory("book","",empty).empty(),"空端无法首次同步");
    auto reject=[](std::vector<Json> input, const char* head="b") {
        try { sync::checkedHistory("book",head,input); } catch(const Fault&) { return; }
        throw std::runtime_error("未拒绝错误的同步历史");
    };
    reject({child});
    reject({root,child,root});
    reject({root,child},"");
    reject({root,child},"missing");
    auto invalid=child;
    invalid["item"]["id"]="other";
    reject({root,invalid});
    invalid=child;
    invalid["parents"]={"a","a"};
    reject({root,invalid});
    invalid=child;
    invalid["time"]["counter"]=-1;
    reject({root,invalid});
    invalid=child;
    invalid["time"]["milliseconds"]=UINT64_MAX;
    reject({root,invalid});
    invalid["time"]["milliseconds"]=0;
    reject({root,invalid});
}

// 协议限制包含根容器与变长前缀。二进制字段允许任意字节，文本和字段名严格按 UTF-8 解释。
void checkWire() {
    auto rejected = [](auto operation) {
        try { operation(); } catch (const Fault&) { return; }
        throw std::runtime_error("未拒绝无效值");
    };
    for (const std::string bad : {"\xc0\x80", "\xe0\x80\x80", "\xed\xa0\x80", "\xf0\x90", "\xf4\x90\x80\x80"}) {
        const auto binary=Json::binary(Bytes(bad.begin(),bad.end()));
        auto packet=wire::encode(binary);
        check(wire::decode(packet)==binary,"二进制字段被当作文本");
        packet[0]=10;
        rejected([&]{ wire::decode(packet); });
        rejected([&]{ wire::encode(bad); });
        rejected([&]{ wire::encode(Json{{bad,1}}); });
    }
    const Json fixture={{"目录😀",Json::array({std::string("x\0y",3),INT64_MIN})}};
    check(wire::decode(wire::encode(fixture))==fixture,"Unicode 与有符号整数回读失败");
    auto rows=Json::array();
    for (int i=0;i<99999;++i) rows.push_back(false);
    check(wire::decode(wire::encode(rows)).size()==99999,"节点上限被提前拒绝");
    rows.push_back(false);
    rejected([&]{ wire::encode(rows); });
    constexpr auto limit=2*1024*1024;
    check(wire::encode(Json::binary(Bytes(limit-4))).size()==limit,"最大合法消息编码失败");
    rejected([&]{ wire::encode(Json::binary(Bytes(limit-3))); });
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

// 转义后表格列数稳定，列表和引用保留每行的缩进，普通管道符不能被重复转义。
void checkMarkdown() {
    const std::string input = R"(<article><table><tr><td>甲|乙</td><td><code>a\\|b</code></td></tr>
        <tr><td>丙<br>丁</td><td>结束</td></tr></table>
        <ol start="12"><li>甲<br>乙</li></ol><blockquote>丙<br>丁</blockquote></article>)";
    std::unique_ptr<PBArchive, decltype(&pb_archive_free)> archive(
        pb_archive_new("md", "示例", "https://example.org/", input.data(), input.size(), 1), pb_archive_free);
    check(bool(archive), "未识别归档内容");
    Output result(pb_archive_finish(archive.get(), "", ""), pb_free_page);
    check(bool(result), "未导出 Markdown");
    const std::string_view text(result.get());
    for (auto expected : {R"(甲\|乙)", R"(a\\\|b)", "丙  <br>丁", "12. 甲  \n    乙", "> 丙  \n> 丁"})
        check(text.find(expected)!=text.npos, expected);
}

// HTML 导出与正文识别共享空白规则，后续 base 不得悄悄改写样式表的来源。
void checkHtml() {
    const std::string input =
        "<head><base target='_self'><base href=''><base href='/wrong/'>"
        "<link rel='alternate\tStyleSheet\nprint' href='a.css'>"
        "<link rel='not-stylesheet' href='wrong.css'><link rel='stylesheet' href='disabled.css' disabled>"
        "<style>p:before{content:'a<<b<'}</style></head>"
        "<body><article>摘要</article><div class='other\tarticle-body\nentry'>选中的正文</div></body>";
    auto make = [&](const char* format) {
        return std::unique_ptr<PBArchive, decltype(&pb_archive_free)>(
            pb_archive_new(format, "标题", "https://example.org/docs/page", input.data(), input.size(), 1),
            pb_archive_free);
    };
    auto page = make("html");
    check(page && pb_archive_count(page.get()) == 1, "样式表识别错误");
    const auto url = pb_archive_url(page.get(), 0);
    check(url && std::string_view(url) == "https://example.org/docs/a.css", "相对资源地址错误");
    const std::string css = "p{color:red}";
    pb_archive_supply(page.get(), 0, url, "text/css", css.data(), css.size());
    Output html(pb_archive_finish(page.get(), "", ""), pb_free_page);
    check(html && std::string_view(html.get()).find(R"(a\3c \3c b\3c )") != std::string_view::npos, "样式转义错误");
    auto article = make("md");
    check(bool(article), "正文提取失败");
    Output md(pb_archive_finish(article.get(), "", ""), pb_free_page);
    check(md && std::string_view(md.get()).find("选中的正文") != std::string_view::npos &&
          std::string_view(md.get()).find("摘要") == std::string_view::npos, "正文容器选择错误");
}
}

// 每个 CTest 用例单独报告失败，避免前一项中断其余契约的验证。
int main(int argc, char** argv) {
    if (argc != 2) return 2;
    try {
        const std::string_view contract(argv[1]);
        if (contract=="lookup") checkLookup();
        else if (contract=="webbody") checkWebBody();
        else if (contract=="davlisting") checkDavListing();
        else if (contract=="sync") checkSync();
        else if (contract=="wire") checkWire();
        else if (contract=="reading") checkReading();
        else if (contract=="markdown") checkMarkdown();
        else if (contract=="html") checkHtml();
        else return 2;
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
