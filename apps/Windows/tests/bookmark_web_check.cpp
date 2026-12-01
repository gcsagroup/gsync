#include "bookmark_web.hpp"
#include <fstream>
#include <iostream>
#include <iterator>

/* 通过本机回环网页样本验证实际 WinHTTP、工作线程和系统 PDF 输出。 */
int wmain(int argc, wchar_t** argv) {
    using namespace pb;
    if (argc != 3) return 2;
    try {
        auto base = utf8(argv[1]); Path folder(argv[2]);
        std::filesystem::create_directories(folder);
        std::vector<BookmarkURL> pages;
        for (auto path : {"/concurrent/1", "/concurrent/2", "/head", "/redirect", "/plain", "/404", "/403"}) {
            BookmarkURL item{}; item.title = "海上日记"; item.url = base + path; pages.push_back(item);
        }
        std::atomic_bool cancelled{};
        Json report;
        for (std::string format : {"check", "md", "pdf", "html"}) {
            std::atomic_int done{};
            auto pagesDone = processPages(pages, format, folder, cancelled, [&] { ++done; });
            if (done != static_cast<int>(pages.size())) throw Fault("批次未完成");
            std::vector<std::wstring> results;
            for (const auto& page : pagesDone) {
                results.push_back(page.status);
                report[format].push_back(utf8(page.status));
            }
            if (results[5] != L"链接失效 · HTTP 404" || results[6] != L"访问受限 · HTTP 403")
                throw Fault("状态分类不符");
            for (size_t i = 0; i < 5; ++i) {
                if (format == "check") {
                    if (results[i] != L"可访问 · HTTP 200") throw Fault("检测失败");
                } else if (!results[i].starts_with(L"已保存")) throw Fault(utf8(results[i]));
                if (format == "pdf") {
                    std::ifstream file(folder / (std::to_wstring(i + 1) + L"-海上日记.pdf"), std::ios::binary);
                    std::string data{std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
                    if (!data.starts_with("%PDF-") || data.rfind("%%EOF") == data.npos) throw Fault("成功回执缺少完整 PDF");
                }
            }
        }
        std::cout << report.dump(); return 0;
    } catch (const std::exception& e) { std::cerr << e.what(); return 1; }
}
