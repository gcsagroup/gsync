// 用合成数据验收 Windows 保险库与 WebDAV；地址策略检查只创建连接对象。
#include "vault.hpp"
#include "bookmark_roots.hpp"
#include "windows_hello.hpp"
#include "browser_setup_check.hpp"
#include <windows.h>
#include <algorithm>
#include <iostream>
#include <map>

using namespace pb;

namespace {
void check(bool value, const char* label) {
    if (!value) throw std::runtime_error(label);
}

bool contains(const std::vector<Entry>& rows, std::string_view title) {
    return std::ranges::any_of(rows, [&](const Entry& row) { return row.title == title; });
}

std::string readSecret(const Path& path) {
    auto raw = readFile(path);
    std::string value(raw.begin(), raw.end());
    value.erase(value.find_last_not_of(" \r\n\t") + 1);
    return value;
}

// 走统一客户端的真实构造入口，覆盖私网边界和容易被不同 URL 解析器混淆的地址写法。
void verifyDavPolicy() {
    auto permits = [](std::wstring_view url) {
        try { (void)webdav(url, L"qa", L""); return true; }
        catch (const Fault& error) {
            const std::string_view reason = error.what();
            if (reason != "此服务器地址需要使用 HTTPS。" && reason != "请输入完整的服务器地址。") throw;
            return false;
        }
    };
    check(permits(L"http://127.0.0.1:49176/dav/") && permits(L"http://localhost/dav/") &&
        permits(L"https://example.invalid/dav/"), "regular DAV");
    for (auto host : {L"10.0.0.1", L"172.16.0.1", L"172.31.255.254", L"192.168.211.1"}) {
        const auto base = L"http://" + std::wstring(host);
        check(permits(base + L":49178/dav/"), "private DAV test endpoint");
        // 自定义端口和标准 HTTP 端口都可以使用，明文限制仍由目标地址决定。
        check(permits(base + L":8081/dav/") && permits(base + L"/dav/"), "custom and default private HTTP ports");
        check(permits(base + L":65535/dav/") && !permits(base + L":65536/dav/") && !permits(base + L":0/dav/"),
              "valid HTTP port range");
    }
    for (auto host : {L"11.0.0.1", L"172.15.255.255", L"172.32.0.1", L"192.169.0.1", L"192.0.2.10",
                      L"example.invalid", L"192.168.211.1.example.invalid", L"10.1", L"010.0.0.1", L"10.0.0.256"}) {
        check(!permits(L"http://" + std::wstring(host) + L":8081/dav/"), "HTTP address boundary");
    }
}

void verifyVault(const Path& fixture, const Path& profile, std::wstring_view endpoint) {
    const auto password = readSecret(fixture / L"vault-master");
    const auto recovery = readSecret(fixture / L"vault-recovery");
    const auto data = readFile(fixture / L"seed" / L"vault" / L"space.gsync");
    auto file = profile / L"vault.gsync";
    std::filesystem::create_directories(profile);

    bool rejected = false;
    try { auto invalid = Vault::restore(file, data, "SYNTHETIC-wrong-secret", false, false); }
    catch (const Fault&) { rejected = true; }
    check(rejected && !std::filesystem::exists(file), "wrong secret must not create a local copy");

    auto altered = Json::parse(data);
    auto ciphertext = decode64(altered["sealedState"].get<std::string>());
    ciphertext.back() ^= 1;
    altered["sealedState"] = base64(ciphertext);
    auto text = altered.dump();
    rejected = false;
    try { auto invalid = Vault::restore(file, Bytes(text.begin(), text.end()), password, false, false); }
    catch (const Fault&) { rejected = true; }
    check(rejected && !std::filesystem::exists(file), "altered data must not create a local copy");

    auto vault = Vault::restore(file, data, recovery, true, false);
    check(vault->entries().size() == 12, "restore v1 by recovery key");
    const auto fingerprint = readFile(file);
    rejected = false;
    try { auto other = Vault::restore(file, data, password, false, false); }
    catch (const Fault&) { rejected = true; }
    check(rejected && readFile(file) == fingerprint, "restore must not replace an existing backup");
    vault.reset();

    auto remote = webdav(std::wstring(endpoint) + L"vault/", L"qa", L"SYNTHETIC-webdav-secret");
    vault = Vault::open(file, password, false, false);
    {
        SessionUnlockKey protectedKey(vault->deviceUnlockKey());
        std::atomic_bool cancelled{true};
        // 已取消的任务必须在检查窗口和调用系统验证前退出，不能取用会话密钥。
        rejected = false;
        try { verifyWindowsHello(nullptr, L"已取消的隔离测试", &cancelled); }
        catch (const Fault& e) { rejected = std::string_view(e.what()).find("已取消") != std::string_view::npos; }
        check(rejected, "cancelled Hello must reject before prompting");
        rejected = false;
        try { auto invalid = protectedKey.openAfterVerification(nullptr, file, false, &cancelled); }
        catch (const Fault&) { rejected = true; }
        check(rejected && readFile(file) == fingerprint, "cancelled Hello must not unlock or modify ciphertext");
    }
    check(vault->sync(*remote).uploaded == 0, "identical encrypted revisions must not upload");
    Entry item;
    item.kind = "login";
    item.title = "Windows Native Test Login";
    item.url = "https://test.example.invalid/";
    item.username = "native-test";
    item.password = "SYNTHETIC-native-password";
    auto id = vault->save(item);
    check(vault->sync(*remote).uploaded == 1, "publish one login revision");
    auto other = Vault::connect(profile / L"other-vault.gsync", *remote, password, false);
    check(other->detail(id).password == item.password && other->entries().size() >= 13, "read back encrypted login");
    item.id = id;
    item.password = "SYNTHETIC-edited-password";
    other->save(item);
    check(other->sync(*remote).uploaded == 1 && vault->sync(*remote).downloaded == 1 &&
        vault->detail(id).password == item.password, "read back encrypted password edit");
}

void verifyBookmarks(const Path& fixture, const Path& profile, std::wstring_view endpoint) {
    const auto password = readSecret(fixture / L"bookmark-master");
    auto remote = webdav(std::wstring(endpoint) + L"bookmarks/", L"qa", L"SYNTHETIC-webdav-secret");
    auto file = profile / L"bookmarks.gsync";
    auto bookmarks = Vault::connect(file, *remote, password, true);
    auto other = Vault::connect(profile / L"other-bookmarks.gsync", *remote, password, true);
    // 两个独立客户端从旧库接入，产生完全相同的迁移修订，重连后没有重复上传。
    bookmarks->sync(*remote);
    auto converged = other->sync(*remote);
    check(converged.uploaded == 0 && converged.downloaded == 0, "independent bookmark migrations converge");
    auto toolbar = bookmarks->detail(bookmarkToolbar);
    check(toolbar.parent.empty() && toolbar.title == "收藏夹栏", "native toolbar root");
    browser_tests::rejected([&] { bookmarks->remove(toolbar.id); });
    browser_tests::rejected([&] { bookmarks->move(toolbar.id, 1); });
    browser_tests::rejected([&] { toolbar.title = "改名"; bookmarks->save(toolbar); });
    if (contains(bookmarks->entries(), "Apple Native Test Bookmark"))
        std::cout << "Apple-origin bookmark read on Windows\n";
    Entry folder;
    folder.kind = "folder";
    folder.title = "Native Test Folder";
    auto folderID = bookmarks->save(folder);
    check(bookmarks->detail(folderID).parent == bookmarkToolbar, "new folders default to toolbar");
    Entry first, second;
    first.kind = second.kind = "bookmark";
    first.title = "Windows Native First";
    second.title = "Windows Native Second";
    first.url = "https://first.example.invalid/";
    second.url = "https://second.example.invalid/";
    first.parent = second.parent = folderID;
    auto firstID = bookmarks->save(first), secondID = bookmarks->save(second);
    bookmarks->move(secondID, -1);
    check(bookmarks->sync(*remote).uploaded >= 3 && other->sync(*remote).downloaded >= 3,
        "publish bookmarks, folder and reordering");
    check(other->detail(secondID).order < other->detail(firstID).order, "read back folder order");
    bookmarks->remove(folderID);
    check(bookmarks->sync(*remote).uploaded == 3 && other->sync(*remote).downloaded == 3 &&
        contains(other->entries(true), first.title) && contains(other->entries(true), second.title), "folder cascade delete");
    bookmarks->recover(folderID);
    bookmarks->recover(secondID);
    check(bookmarks->sync(*remote).uploaded == 2 && other->sync(*remote).downloaded == 2 &&
        other->detail(secondID).parent == folderID && !other->detail(secondID).deleted, "recover folder and item");
    check(other->sync(*remote).uploaded == 0, "empty sync after convergence");
}

// 只接受已知结构的合成示例。恢复到新文件并回读，口令走标准输入，保留条目和空间身份。
void regenerateDemo(const Path& source, const Path& destination) {
    std::string password;
    std::getline(std::cin, password);
    auto vault = Vault::restore(destination, readFile(source), password, false, true);
    vault = Vault::open(destination, password, false, true);
    SecureZeroMemory(password.data(), password.size());
    check(vault->name() == "收藏夹示例", "unexpected demo vault");
    auto rows = vault->entries();
    std::vector<std::string> top, toolbar;
    std::map<std::string, std::string> parents;
    for (const auto& row : rows) {
        if (row.parent.empty()) top.push_back(row.title);
        if (row.parent == bookmarkToolbar) toolbar.push_back(row.title);
        if (row.kind == "folder") parents[row.title] = row.parent;
    }
    check(top == std::vector<std::string>{"收藏夹栏","其他收藏夹"} && vault->bookmarkURLs().size() == 30, "demo roots / URL count");
    check(toolbar == std::vector<std::string>{"中文目录 1","中文目录 2","中文目录 3","中文目录 4","中文目录 5"}, "demo toolbar");
    for (const auto& [child, parent] : {std::pair{"二级目录","中文目录 1"}, std::pair{"三级目录","二级目录"}})
        check(vault->detail(parents.at(child)).title == parent, "nested demo folder");
}
}

int wmain(int argc, wchar_t** argv) {
    try {
        if (argc == 4 && std::wstring_view(argv[1]) == L"--regenerate-demo-bookmarks") {
            regenerateDemo(argv[2], argv[3]);
            return 0;
        }
        if ((argc == 3 || argc == 4) && std::wstring_view(argv[1]) == L"--browser-setup") {
            // 只给启动本次合成测试的父进程交付临时通道密钥，正常运行不向终端或文件打印。
            const bool pipe = argc == 4 && std::wstring_view(argv[3]) == L"--test-keys" &&
                              GetFileType(GetStdHandle(STD_OUTPUT_HANDLE)) == FILE_TYPE_PIPE;
            if (argc == 4 && !pipe) return 2;
            const auto keys = browser_tests::check(argv[2]);
            if (pipe) std::cout << keys.dump();
            else std::cout << "Edge, Chrome and Firefox native setup passed\n";
            return 0;
        }
        verifyDavPolicy();
        if (argc == 2 && std::wstring_view(argv[1]) == L"--dav-policy") return 0;
        check(argc == 4, "usage: VaultCheck <fixture-root> <profile-root> <webdav-base>");
        verifyVault(argv[1], argv[2], argv[3]);
        verifyBookmarks(argv[1], argv[2], argv[3]);
        std::cout << "Windows native AES-GCM, recovery, negative archive checks, WebDAV, order and tombstones passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
