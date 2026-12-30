// 以临时目录模拟两个服务窗口，过期或不可回读的配置都不能覆盖现有的发布清单。
#include "shared_directories.hpp"
#include <QTemporaryDir>
#include <iostream>

using namespace pb::davhost;

namespace {
void reject(auto action) {
    try { action(); }
    catch (const pb::Fault&) { return; }
    throw std::runtime_error("应拒绝无效的共享目录清单");
}
}

int main() {
    try {
        QTemporaryDir temp;
        if (!temp.isValid()) return 1;
        const pb::Path root(temp.filePath("store").toStdWString());
        const auto file = root / L"webdav-directories.json";
        const DirectoryList first{L"Z", L"工作", L"alpha"};
        reject([&] { saveDirectories(root, {}, {L"../invalid"}); });
        if (std::filesystem::exists(root)) return 1;
        saveDirectories(root, {}, first);
        if (loadDirectories(root) != first) return 1;
        const auto original = pb::readFile(file);
        for (const DirectoryList& invalid : {DirectoryList{L"Desk", L"desk"}, DirectoryList{L"CON.txt"},
                DirectoryList{L"manifest.pbv"}, DirectoryList{L"webdav-directories.json"}})
            reject([&] { saveDirectories(root, first, invalid); });
        reject([&] { saveDirectories(root, {}, {}); });
        if (pb::readFile(file) != original) return 1;

        // 前后空白不影响 JSON 含义，原字节不变证明幂等保存没有重写。
        auto formatted = original;
        formatted.push_back('\n');
        pb::writeAtomic(file, formatted);
        saveDirectories(root, first, first);
        if (pb::readFile(file) != formatted) return 1;
        saveDirectories(root, first, {});
        if (!loadDirectories(root).empty()) return 1;
        const std::string duplicate = R"(["a","A"])";
        pb::writeAtomic(file, pb::Bytes(duplicate.begin(), duplicate.end()));
        reject([&] { loadDirectories(root); });
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
