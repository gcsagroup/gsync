#pragma once
// 从测试 EXE 的真实资源准备三个扩展。注册表只写独占测试子键，文件和收藏夹均由调用方隔离。
#include "browser_setup.hpp"
#include "browser_test_registry.hpp"
#include "sql_vault.hpp"
#include "bookmark_roots.hpp"
#include <limits>
#include <set>

namespace browser_tests {
using namespace pb;

inline void expect(bool value, const char* contract) { if (!value) throw Fault(contract); }
template<typename F> void rejected(F action) {
    try { action(); } catch (const Fault&) { return; }
    throw Fault("授权边界应拒绝此次请求。");
}

// 用独立程序名在当前测试进程映射 App Paths，安装检测不依赖开发机是否装了对应浏览器。
inline void checkDetection(const Path& root) {
    TestRegistry registry;
    registry.mapCurrentUser();
    const BrowserTarget target{"test", L"Test", L"gsync-browser-qa.exe", L"gsync-browser-qa.exe", L"", L"", 0};
    registry.registerApp(target, root / L"bookmarks.gsync");
    expect(browserExecutable(target).empty(), "不能接受名称错误的现有文件");
    const auto program = root / L"Browser QA" / target.executable;
    registry.registerApp(target, program);
    expect(browserExecutable(target).empty(), "残留注册不能视为已安装");
    std::filesystem::create_directories(program.parent_path());
    writeAtomic(program, Bytes{'Q','A'});
    expect(browserExecutable(target) == program, "自定义目录和缺失图标不应影响浏览器识别");
}

// 只创建全新的合成统一库，返回的测试密钥供同一临时目录的宿主往返测试使用。
inline Json check(const Path& root) {
    auto store = SqlVault::create(root / L"bookmarks.gsync", "synthetic-window-test");
    auto vault = Vault::view(store, root, true);
    for (int i = 0; i < 24; ++i) {
        Entry entry;
        entry.kind = i == 1 ? "folder" : "bookmark";
        entry.title = "Example " + std::to_string(i);
        entry.parent = bookmarkToolbar;
        if (entry.kind == "bookmark") entry.url = "https://example.invalid/";
        vault->save(entry);
    }
    checkDetection(root);
    TestRegistry registry;
    BrowserSetup setup(root);
    Json testKeys = Json::object();
    std::set<std::string> identities;
    std::set<Bytes> invitations, tokens;
    for (size_t i = 0; i < browserTargets.size(); ++i) {
        const auto& target = browserTargets[i];
        rejected([&] { setup.invitation(i); });
        rejected([&] { vault->browserPairingKey(false, target.channel); });
        auto package = setup.prepare(i, registry.key);
        const auto host = Json::parse(readFile(package.parent_path() / L"host.json"));
        const auto manifest = Json::parse(readFile(package / L"manifest.json"));
        const auto invitation = setup.invitation(i);
        expect(invitation.size() == 32 && invitations.insert(invitation).second &&
               decode64(Json::parse(readFile(package / L"invitation.json")).at("invitation").get<std::string>()) == invitation, "短期邀请应独立");
        const bool firefox = i == browserIndex("firefox");
        const auto identity = host.at(firefox ? "allowed_extensions" : "allowed_origins");
        expect(identity.size() == 1 && identities.insert(identity[0].get<std::string>()).second, "仅授权对应扩展");
        expect(firefox ? manifest.at("browser_specific_settings").at("gecko").at("id") == identity[0]
                       : manifest.contains("key"), "扩展身份须稳定");
        expect(!manifest.contains("web_accessible_resources") && !manifest.contains("host_permissions") &&
               host.at("name") == std::string("com.gcsa.gsync.") + target.channel, "仅允许独立本机通道");
        auto subkey = std::wstring(L"Software\\") + target.registry + L"\\NativeMessagingHosts\\" + wide(host.at("name").get<std::string>());
        wchar_t registered[32768]{};
        DWORD size = sizeof(registered);
        expect(RegGetValueW(registry.key, subkey.c_str(), nullptr, RRF_RT_REG_SZ | RRF_SUBKEY_WOW6432KEY,
                            nullptr, registered, &size) == ERROR_SUCCESS &&
               Path(registered) == package.parent_path() / L"host.json", "宿主路径注册错误");
        // 首次加载或旧版本没留下配置记录时，后台回执不能替用户选定浏览器配置。
        expect(!setup.setDirect(i, true), "尚未记录配置时应提示手动同步");
        setup.connected(i, "profile-a");
        expect(setup.progress(i) == BrowserProgress::waiting, "未领取邀请时不能确认首次同步");
        setup.claim(i, "profile-a");
        setup.claim(i, "profile-a");
        rejected([&] { setup.claim(i, "profile-b"); });
        auto token = vault->browserPairingKey(true, target.channel);
        expect(token != invitation && tokens.insert(token).second && token == vault->browserPairingKey(false, target.channel),
               "长期密钥应按浏览器独立，能够在配对后读取");
        testKeys[target.channel] = base64(token);
        setup.connected(i, "profile-b");
        expect(setup.invitation(i) == invitation && setup.progress(i) == BrowserProgress::paired, "其他配置的回执不能结束邀请");
        setup.connected(i, "profile-a");
        rejected([&] { setup.invitation(i); });
        expect(!std::filesystem::exists(package / L"invitation.json") && setup.status(i) == L"已连接" &&
               setup.progress(i) == BrowserProgress::synced, "本轮配置的回执确认成功并清理邀请");
        // 三种浏览器重开后都只接受明确选择的上次配置。返回安装步骤必须立即停止自动重连。
        BrowserSetup reopened(root);
        reopened.prepare(i, registry.key);
        reopened.connected(i, "profile-a");
        expect(reopened.progress(i) == BrowserProgress::waiting, "未选择直接连接");
        expect(reopened.setDirect(i, true), "重开后应识别上次配置");
        reopened.connected(i, "profile-b");
        expect(reopened.progress(i) == BrowserProgress::waiting, "旁观配置不能确认重连");
        reopened.setDirect(i, false);
        reopened.connected(i, "profile-a");
        expect(reopened.progress(i) == BrowserProgress::waiting, "切回安装后须重新配对");
        reopened.setDirect(i, true);
        reopened.connected(i, "profile-a");
        expect(reopened.progress(i) == BrowserProgress::synced && !std::filesystem::exists(package / L"invitation.json"),
               "上次配置凭认证同步回执完成重连");

        // 另一配置主动配对后，优先等待新的领取者，旧配置的定时同步不能抢先完成向导。
        reopened.prepare(i, registry.key);
        reopened.setDirect(i, true);
        reopened.claim(i, "profile-b");
        reopened.connected(i, "profile-a");
        expect(reopened.progress(i) == BrowserProgress::paired, "旧配置不应覆盖新的领取者");
        reopened.finish(i);
        expect(!std::filesystem::exists(package / L"invitation.json"), "关闭直连向导后应撤销邀请");
    }
    rejected([&] { vault->browserPairingKey(false); });
    rejected([&] { vault->browserPairingKey(true, "../edge"); });
    setup.prepare(0, registry.key);
    expect(setup.expire(std::numeric_limits<ULONGLONG>::max()), "过期必须刷新状态");
    setup.connected(0, "profile-a");
    expect(setup.progress(0) == BrowserProgress::expired, "以前配对的同步不能将过期向导变成成功");
    rejected([&] { setup.claim(0, "profile-a"); });
    setup.prepare(1, registry.key);
    setup.reset();
    expect(setup.progress(1) == BrowserProgress::idle, "锁库后关闭向导");
    rejected([&] { setup.invitation(1); });
    return testKeys;
}
}
