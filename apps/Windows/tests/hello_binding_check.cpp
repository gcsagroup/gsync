// 独立测试程序只替换需要真人 PIN 的 Passport 调用。其余均使用真实 DPAPI、临时配置与 SQLCipher 库。
#include "hello_binding.hpp"
#include "passport_key.hpp"
#include "vault_platform.hpp"
#include <QCoreApplication>
#include <QTemporaryDir>
#include <cstdio>
#include <map>

namespace {
void require(bool ok, const char *reason) {
    if (!ok) throw std::runtime_error(reason);
}
template<class Action> void mustFail(Action action) {
    try { action(); }
    catch (const pb::Fault &) { return; }
    catch (const std::filesystem::filesystem_error &) { return; }
    throw std::runtime_error("unexpected success");
}

// 以随机票据索引临时库密钥。票据本身不能开库，测试可模拟用户取消及系统拒绝撤销。
struct TestKey { pb::Bytes ticket, key; };
std::map<std::wstring, TestKey> keys;
bool refuse{};
int prompts{};
}

namespace pb::passport {
// 模拟系统签发。不同库或取消后重试不得复用上一份标识。
Bytes wrap(const std::wstring &id, HWND, Bytes vaultKey) {
    require(!keys.contains(id), "duplicate system key");
    if (refuse) throw Fault("用户取消");
    return keys.emplace(id, TestKey{randomBytes(256), std::move(vaultKey)}).first->second.ticket;
}
// 每次打开都记录一次请求，只有配对票据才会进入回调。
void unwrap(const std::wstring &id, HWND, const Bytes &sealed, const std::function<void(const Bytes &)> &use) {
    ++prompts;
    if (refuse || !keys.contains(id) || keys.at(id).ticket != sealed) throw Fault("系统拒绝");
    use(keys.at(id).key);
}
// 模拟撤销失败时要求已有配置保留，可重试。
void erase(const std::wstring &id) {
    if (refuse) throw Fault("不能撤销");
    if (auto it = keys.find(id); it != keys.end()) {
        secureClear(it->second.key.data(), it->second.key.size());
        keys.erase(it);
    }
}
}

int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    try {
        QTemporaryDir dir;
        require(dir.isValid(), "temporary directory unavailable");
        const pb::Path profile(dir.filePath("profile").toStdWString());
        const auto a = dir.filePath("甲.gsync"), b = dir.filePath("乙.gsync");
        const auto open = [&](const QString &file) {
            return HelloBinding::unlock(profile, file, nullptr, std::atomic_bool{false});
        };
        auto first = pb::SqlVault::create(a.toStdWString(), "test-first");
        auto second = pb::SqlVault::create(b.toStdWString(), "test-second");
        const auto firstId = first->identity(), secondId = second->identity();
        HelloBinding one(profile, a, first->fileSalt()), two(profile, b, second->fileSalt());
        require(!one.registered() && !HelloBinding::hasRecords(profile, "https://example.test/a.gsync"),
                "unexpected initial or remote enrollment");

        // 用户取消、设置窗口关闭、写入失败都不允许留下可用记录或新的系统私钥。
        refuse = true;
        mustFail([&] { HelloBinding::Enrollment pending(profile, a, nullptr, *first); });
        refuse = false;
        { HelloBinding::Enrollment pending(profile, a, nullptr, *first); }
        mustFail([&] { HelloBinding::Enrollment(a.toStdWString(), a, nullptr, *first).commit(); });
        require(keys.empty() && !one.registered(), "abandoned authorization was published");

        HelloBinding::Enrollment(profile, a, nullptr, *first).commit();
        require(one.registered() && !two.registered() &&
                !HelloBinding(profile, b, first->fileSalt()).registered(), "enrollment leaked across paths");
        HelloBinding::Enrollment(profile, b, nullptr, *second).commit();
        first.reset();
        second.reset();
        // 销毁全部原始连接，凭持久记录重建授权。取消解锁不能把用户的开关清掉。
        refuse = true;
        mustFail([&] { open(a); });
        mustFail([&] { one.remove(); });
        refuse = false;
        require(one.registered() && open(a)->identity() == firstId && open(b)->identity() == secondId &&
                prompts == 3, "enrollment lost or authorization skipped");
        mustFail([&] { HelloBinding::unlock(profile, a, nullptr, std::atomic_bool{true}); });

        // 同路径换库必须在调用系统验证前阻断。原文件复原后撤销 A 不能影响 B。
        const auto moved = dir.filePath("原始.gsync");
        std::filesystem::rename(a.toStdWString(), moved.toStdWString());
        std::filesystem::copy_file(b.toStdWString(), a.toStdWString());
        mustFail([&] { open(a); });
        mustFail([&] { open(moved); });
        require(prompts == 3, "other vault prompted with previous authorization");
        std::filesystem::remove(a.toStdWString());
        std::filesystem::rename(moved.toStdWString(), a.toStdWString());
        one.remove();
        require(!one.registered() && keys.size() == 1 && open(b)->identity() == secondId, "wrong key revoked");
        mustFail([&] { open(a); });

        // 篡改记录必须在进入 Passport 前被拒绝，且不影响主密码。恢复原始测试记录后正常撤销。
        const auto folder = std::filesystem::directory_iterator(profile / L"hello-v1")->path();
        const auto record = std::filesystem::directory_iterator(folder)->path();
        const auto saved = pb::readFile(record);
        auto broken = saved;
        broken.back() ^= 1;
        pb::writeAtomic(record, broken);
        mustFail([&] { open(b); });
        require(!two.registered() && prompts == 4 &&
                pb::SqlVault::open(b.toStdWString(), "test-second")->identity() == secondId,
                "invalid record prevented fallback or requested authentication");
        pb::writeAtomic(record, saved);
        two.remove();
        require(keys.empty() && !two.registered(), "authorization remained after disabling");
        // 只在调用方新指定的空目录生成跨进程用例。测试进程退出后不再有任何可用的模拟私钥。
        const auto args = app.arguments();
        if (args.size() == 3 && args[1] == "--fixture") {
            const pb::Path root(args[2].toStdWString());
            require(std::filesystem::create_directory(root), "fixture must use a new directory");
            const auto file = args[2] + "/restart.gsync";
            auto store = pb::SqlVault::create(file.toStdWString(), "restart-fixture");
            HelloBinding::Enrollment(root, file, nullptr, *store).commit();
            const auto path = file.toUtf8();
            pb::writeAtomic(root / L"last-location", pb::Bytes(path.begin(), path.end()));
            pb::passport::erase(keys.begin()->first);
        }
        std::puts("Windows Hello per-vault binding checks passed");
        return 0;
    } catch (const std::exception &e) {
        std::fprintf(stderr, "HelloBindingCheck: %s\n", e.what());
        return 1;
    }
}
