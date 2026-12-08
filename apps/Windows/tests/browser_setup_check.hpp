#pragma once
// 从测试 EXE 的真实资源准备三个扩展。注册表只写独占测试子键，文件和收藏夹均由调用方隔离。
#include "browser_setup.hpp"
#include <limits>
#include <set>

namespace browser_tests {
using namespace pb;

// 用独占的测试子键代替当前用户根。若同名子键已存在则退出，避免测试清理既有数据。
class TestRegistry {
public:
    TestRegistry() {
        DWORD created{};
        if (RegCreateKeyExW(HKEY_CURRENT_USER, path_.c_str(), 0, nullptr, 0, KEY_ALL_ACCESS,
                            nullptr, &key, &created) != ERROR_SUCCESS || created != REG_CREATED_NEW_KEY)
            throw Fault("无法创建独占测试注册表。");
    }
    ~TestRegistry() {
        RegDeleteTreeW(key, nullptr);
        RegCloseKey(key);
        RegDeleteKeyW(HKEY_CURRENT_USER, path_.c_str());
    }
    HKEY key{};
private:
    std::wstring path_ = L"Software\\PBsync-QA-" + std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(GetTickCount64());
};

inline void expect(bool value, const char* contract) { if (!value) throw Fault(contract); }
template<typename F> void rejected(F action) {
    try { action(); } catch (const Fault&) { return; }
    throw Fault("授权边界应拒绝此次请求。");
}

// 单次运行校验包身份、注册表白名单、邀请互斥/过期/锁库和持久授权的浏览器隔离。
inline void check(const Path& root) {
    TestRegistry registry;
    BrowserSetup setup(root);
    auto vault = Vault::restore(root / L"bookmarks.pbsync", readFile(root / L"seed" / L"space.pbsync"),
                                "synthetic-window-test", false, true);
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
               host.at("name") == std::string("com.gcsa.pbsync.") + target.channel, "仅允许独立本机通道");
        auto subkey = std::wstring(L"Software\\") + target.registry + L"\\NativeMessagingHosts\\" + wide(host.at("name").get<std::string>());
        wchar_t registered[32768]{};
        DWORD size = sizeof(registered);
        expect(RegGetValueW(registry.key, subkey.c_str(), nullptr, RRF_RT_REG_SZ | RRF_SUBKEY_WOW6432KEY,
                            nullptr, registered, &size) == ERROR_SUCCESS &&
               Path(registered) == package.parent_path() / L"host.json", "宿主路径注册错误");
        setup.claim(i, "profile-a");
        setup.claim(i, "profile-a");
        rejected([&] { setup.claim(i, "profile-b"); });
        auto token = vault->browserPairingKey(true, target.channel);
        expect(token != invitation && tokens.insert(token).second && token == vault->browserPairingKey(false, target.channel),
               "长期密钥应按浏览器独立，能够在配对后读取");
        setup.connected(i, "profile-b");
        expect(setup.invitation(i) == invitation && setup.progress(i) == BrowserProgress::paired, "其他配置的回执不能结束邀请");
        setup.connected(i, "profile-a");
        rejected([&] { setup.invitation(i); });
        expect(!std::filesystem::exists(package / L"invitation.json") && setup.status(i) == L"已连接" &&
               setup.progress(i) == BrowserProgress::synced, "本轮配置的回执确认成功并清理邀请");
        if (firefox) {
            // 客户端重开时仍能识别显式选择重连的旧配置；旁观配置或仅开启安装向导都不能完成本轮连接。
            BrowserSetup reopened(root);
            reopened.prepare(i, registry.key);
            reopened.connected(i, "profile-a");
            expect(reopened.progress(i) == BrowserProgress::waiting, "未选择直接连接");
            reopened.resumeFirefox();
            reopened.connected(i, "profile-b");
            expect(reopened.progress(i) == BrowserProgress::waiting, "其他 Firefox 配置不能确认重连");
            reopened.connected(i, "profile-a");
            expect(reopened.progress(i) == BrowserProgress::synced && !std::filesystem::exists(package / L"invitation.json"),
                   "上次 Firefox 配置凭认证同步回执完成重连");
        }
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
}
}
