// 使用临时目录内的合成条目验证真实 SQLCipher 文件、跨视图事务、过期提交和局部写入。
#include "sql_vault.hpp"
#include "vault_features.hpp"
#include <algorithm>
#include <iostream>
#include "vault_write_measure.hpp"

using namespace pb;

namespace {
void check(bool passed, const char* message) {
    if (!passed) throw std::runtime_error(message);
}
template<class F> void rejected(F operation) {
    try { operation(); } catch (const Fault&) { return; }
    throw std::runtime_error("意外接受了无效操作");
}
}

int wmain(int argc, wchar_t** argv) {
    try {
        if (argc == 3 && std::wstring_view(argv[2]) == L"--measure") {
            measure::run(argv[1],10000);
            measure::run(argv[1],100000);
            return 0;
        }
        if (argc == 3 && std::wstring_view(argv[2]) == L"--verify-android") {
            const Path file(argv[1]);
            auto view = Vault::view(SqlVault::open(file,"测试口令"), file.parent_path() / "profile", false);
            const auto sample=view->site("https://moved.example.test:8443").at(0);
            const auto descriptor=view->attachments(sample.id).back();
            check(descriptor.at("name")=="Android.bin" && view->attachment(sample.id,descriptor.at("id").get<std::string>()).at(4)==7,
                  "Android 分块附件无法用 Windows 解密");
            for (const auto& login : view->entries())
                if (login.title == "Android local" && view->detail(login.id).password == "device-test") return 0;
            throw std::runtime_error("Android 保存的密码无法用 Windows 解密");
        }
        if (argc != 2) return 2;
        const Path folder(argv[1]);
        const Path file = folder / L"中文保险库.gsync";
        auto storage = SqlVault::create(file, "测试口令");
        // 重复整块与短尾块可完整回读；错误的尾块引用不能被误当作前一块的前缀。
        const Bytes repeated(3*attachmentBlocks::width+9,0x36);
        auto descriptor=attachmentBlocks::create(*storage,"sample","repeated.bin",repeated,{});
        check(attachmentBlocks::read(*storage,descriptor)==repeated,"重复附件块回读不一致");
        auto invalid=descriptor;
        invalid["remoteSize"]=static_cast<double>(repeated.size())+0.5;
        rejected([&] { attachmentBlocks::read(*storage,invalid); });
        invalid=descriptor;
        invalid["chunks"][3]=descriptor.at("chunks").at(0);
        invalid["chunks"][3]["size"]=9;
        rejected([&] { attachmentBlocks::read(*storage,invalid); });
        invalid=descriptor;
        invalid["chunks"][1]["size"]=0;
        rejected([&] { attachmentBlocks::read(*storage,invalid); });
        rejected([&] { SqlVault::create(file, "other"); });
        // 凭据验证失败只引导核对密码或密钥，文件状态不能由解密失败推断。
        try {
            SqlVault::open(file, "invalid");
            throw std::runtime_error("错误凭据通过验证");
        } catch (const KeyRejected& error) {
            check(std::string_view(error.what())=="无法解锁，请核对主密码或恢复密钥。","解锁提示不符");
        }
        auto books = Vault::view(storage, folder / "profile", true);
        auto logins = Vault::view(storage, folder / "profile", false);
        Entry bookmark{};
        bookmark.kind = "bookmark"; bookmark.title = "synthetic bookmark"; bookmark.url = "https://example.test/";
        auto book = books->save(bookmark);
        check(books->entries().size() == 3 && logins->entries().empty(), "收藏夹目录错误");
        Entry login{};
        login.kind = "login"; login.title = "synthetic credential"; login.username = "test";
        login.password = "synthetic-local-secret-80519";
        login.url = bookmark.url;
        // 让一个无关历史版本跨越多个数据页。修改收藏标题时大部分密文页应逐字节相同。
        login.notes.assign(512 * 1024, 'A');
        auto account = logins->save(login);
        const auto before = readFile(file);
        auto edit = books->detail(book);
        edit.title = "changed bookmark";
        books->save(edit);
        rejected([&] { books->save(edit); });
        auto after = readFile(file);
        size_t identical{};
        for (size_t offset = 0; offset + 4096 <= std::min(before.size(), after.size()); offset += 4096)
            if (std::equal(before.begin()+offset, before.begin()+offset+4096, after.begin()+offset)) ++identical;
        check(identical >= 100, "无关页被重写");
        check(std::search(after.begin(), after.end(), login.password.begin(), login.password.end()) == after.end(),
              "文件含有明文凭据");
        auto other = SqlVault::open(file, "测试口令");
        auto stale = other->generation();
        auto revision = other->revision(true, book);
        books->remove(book);
        std::array batch{revision};
        rejected([&] { other->commit(true, stale, batch); });
        check(books->entries(true).size() == 1, "并发提交覆盖了回收站");
        books->recover(book);
        check(logins->entries()[0].password.empty(), "列表泄露密码");
        // 外形只选择验证顺序：需同时支持原始密钥和恰好有相同 Base64 外形的主密码。
        auto encoded = base64(storage->recoveryKey());
        auto recovered = SqlVault::unlock(file, encoded);
        rejected([&] { storage->verifyMasterPassword(encoded); });
        auto ambiguous = folder / "same-shape.gsync";
        auto otherVault = SqlVault::create(ambiguous, base64(Bytes(32, 7)));
        check(SqlVault::unlock(ambiguous,base64(Bytes(32, 7)))->identity()==otherVault->identity(),
              "同形主密码无法解锁");
        rejected([&] { SqlVault::unlock(ambiguous,encoded); });
        auto reopened = Vault::view(recovered, folder / "profile", false);
        check(reopened->detail(account).password == login.password, "统一文件重新打开后密码不符");
        check(books->detail(book).title == edit.title, "恢复后标题不符");
        featureTest::verify(storage,folder/"profile",folder/"backup.gsync");
        std::cout << "SQLCipher vault checks passed, unchanged 4 KiB pages: " << identical << "\n";
        return 0;
    } catch (const std::exception& error) { std::cerr << error.what() << '\n'; return 1; }
}
