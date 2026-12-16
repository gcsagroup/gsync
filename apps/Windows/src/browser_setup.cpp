// 释放随 EXE 构建的三个仅书签扩展，并按用户选择注册一个 Native Messaging 宿主。
// 注册只写当前用户，浏览器自己的安装确认和开发者模式由用户控制。
#include "browser_setup.hpp"
#include "browser_install_guide.hpp"
#include <bcrypt.h>
#include <shellapi.h>
#include <shlobj.h>
#include <algorithm>

namespace pb {
const std::array<BrowserTarget, 3> browserTargets{{
    {"edge", L"Edge", L"msedge.exe", L"Microsoft\\Edge\\Application\\msedge.exe", L"Microsoft\\Edge", L"edge://extensions/", 310},
    {"chrome", L"Chrome", L"chrome.exe", L"Google\\Chrome\\Application\\chrome.exe", L"Google\\Chrome", L"chrome://extensions/", 311},
    {"firefox", L"Firefox", L"firefox.exe", L"Mozilla Firefox\\firefox.exe", L"Mozilla", L"about:debugging#/runtime/this-firefox", 312}
}};

size_t browserIndex(std::string_view channel) {
    for (size_t i = 0; i < browserTargets.size(); ++i)
        if (channel == browserTargets[i].channel) return i;
    throw Fault("未知浏览器通道。");
}

Path browserExecutable(const BrowserTarget& target) {
    // App Paths 可能来自当前用户。限制到本机固定盘和对应程序名，不能把参数、网络路径或其他程序交给启动器。
    const auto usable = [&](const Path& path) {
        std::error_code error;
        return path.is_absolute() && !path.native().starts_with(L"\\\\") &&
               _wcsicmp(path.filename().c_str(), target.executable) == 0 &&
               GetDriveTypeW(path.root_path().c_str()) == DRIVE_FIXED &&
               std::filesystem::is_regular_file(path, error);
    };
    const std::wstring key = std::wstring(L"Software\\Microsoft\\Windows\\CurrentVersion\\App Paths\\") + target.executable;
    for (auto hive : {HKEY_CURRENT_USER, HKEY_LOCAL_MACHINE}) {
        // 兼容 32 位安装器和带双引号的完整路径，失效注册不妨碍查找默认安装位置。
        for (DWORD view : {RRF_SUBKEY_WOW6464KEY, RRF_SUBKEY_WOW6432KEY}) {
            wchar_t value[32768]{};
            DWORD size = sizeof(value);
            if (RegGetValueW(hive, key.c_str(), nullptr, RRF_RT_REG_SZ | view, nullptr, value, &size) != ERROR_SUCCESS)
                continue;
            std::wstring_view path(value);
            if (path.size() >= 2 && path.front() == L'"' && path.back() == L'"')
                path = path.substr(1, path.size() - 2);
            if (usable(path)) return Path(path);
        }
    }
    for (auto variable : {L"ProgramFiles", L"ProgramFiles(x86)", L"LOCALAPPDATA"}) {
        if (auto base = _wgetenv(variable)) {
            auto path = Path(base) / target.programPath;
            if (usable(path)) return path;
        }
    }
    return {};
}

namespace {
void writeText(const Path& file, const std::string& text) {
    writeAtomic(file, Bytes(text.begin(), text.end()));
}

Json unpack(const BrowserTarget& target, const Path& directory) {
    auto module = GetModuleHandleW(nullptr);
    auto resource = FindResourceW(module, MAKEINTRESOURCEW(target.resource), RT_RCDATA);
    if (!resource) throw Fault("当前程序缺少所选浏览器的扩展包。");
    auto data = static_cast<const char*>(LockResource(LoadResource(module, resource)));
    if (!data) throw Fault("无法读取浏览器扩展包。");
    auto package = Json::parse(data, data + SizeofResource(module, resource));
    std::filesystem::create_directories(directory);
    // 内置资源都是平铺文件。更新同名文件，不递归清空用户目录，也不随包写入任何授权材料。
    for (auto& [filename, contents] : package.at("files").items()) {
        const Path name = wide(filename);
        if (name.empty() || name != name.filename() || name == L"." || name == L"..") throw Fault("扩展包路径无效。");
        const auto& content = contents.get_ref<const std::string&>();
        if (name.extension() == L".png") writeAtomic(directory / name, decode64(content));
        else writeText(directory / name, content);
    }
    return package.at("identity");
}

void registerHost(HKEY userRegistry, const BrowserTarget& target, const Path& manifest, const Json& identity) {
    std::wstring exe(32768, L'\0');
    auto length = GetModuleFileNameW(nullptr, exe.data(), static_cast<DWORD>(exe.size()));
    if (!length || length >= exe.size()) throw Fault("无法定位 Gsync 程序。");
    exe.resize(length);
    // 使用独立的宿主注册名，防止旧注册指向另一份用户配置，也不覆盖用户已有的注册。
    const auto host = std::string("com.gcsa.gsync.") + target.channel;
    Json config{{"name", host}, {"path", utf8(exe)}, {"description", "Gsync bookmarks"}, {"type", "stdio"}};
    config[target.channel == std::string_view("firefox") ? "allowed_extensions" : "allowed_origins"] = Json::array({identity});
    const auto subkey = std::wstring(L"Software\\") + target.registry + L"\\NativeMessagingHosts\\" + wide(host);
    HKEY key{};
    if (RegCreateKeyExW(userRegistry, subkey.c_str(), 0, nullptr, 0,
                        KEY_QUERY_VALUE | KEY_SET_VALUE | KEY_WOW64_32KEY, nullptr, &key, nullptr) != ERROR_SUCCESS)
        throw Fault("无法注册当前用户的浏览器连接。");
    struct Close { HKEY key; ~Close() { RegCloseKey(key); } } close{key};
    wchar_t previous[32768]{};
    DWORD size = sizeof(previous);
    auto status = RegGetValueW(key, nullptr, nullptr, RRF_RT_REG_SZ, nullptr, previous, &size);
    if (status != ERROR_FILE_NOT_FOUND && (status != ERROR_SUCCESS || _wcsicmp(previous, manifest.c_str()) != 0))
        throw Fault("此浏览器的宿主名已有其他注册，请检查原配置。");
    writeText(manifest, config.dump());
    const DWORD bytes = static_cast<DWORD>((manifest.native().size() + 1) * sizeof(wchar_t));
    if (RegSetValueExW(key, nullptr, 0, REG_SZ, reinterpret_cast<const BYTE*>(manifest.c_str()), bytes) != ERROR_SUCCESS)
        throw Fault("浏览器宿主注册失败。");
}
}

Path BrowserSetup::directory(size_t index) const {
    return root_ / L"BrowserConnections" / browserTargets.at(index).channel;
}

std::optional<BrowserInstallation> BrowserSetup::begin(size_t index) {
    auto exe = browserExecutable(browserTargets.at(index));
    if (exe.empty()) return std::nullopt;
    return BrowserInstallation{std::move(exe), prepare(index)};
}
// 关闭任一界面的向导都撤销未领取的邀请，已完成的配对状态继续保留。
void BrowserSetup::finish(size_t index) {
    if (progress(index)==BrowserProgress::waiting || progress(index)==BrowserProgress::paired) {
        clear(index);
        slots_[index].status=slots_[index].hasSynced ? L"已连接" : L"已关闭向导，可重新连接";
    }
}
void BrowserSetup::start(size_t index, HWND owner) {
    const auto& target = browserTargets.at(index);
    try {
        for (;;) {
            auto install = begin(index);
            if (!install) return;
            const auto result = showBrowserInstallGuide(owner, target, install->executable, install->directory,
                [this, index] { expire(); return progress(index); },
                [this, index](bool direct) { return setDirect(index, direct); });
            if (result != GuideResult::renew || progress(index) != BrowserProgress::expired) break;
        }
        finish(index);
    } catch (...) {
        clear(index);
        slots_[index].status = L"连接未完成";
        throw;
    }
}

Path BrowserSetup::prepare(size_t index, HKEY userRegistry) {
    const auto& target = browserTargets.at(index);
    const auto folder = directory(index);
    const auto extension = folder / L"extension";
    clear(index);
    auto& slot = slots_[index];
    slot.status = L"正在准备扩展";
    try {
        auto identity = unpack(target, extension);
        registerHost(userRegistry, target, folder / L"host.json", identity);
        // 旧版仅为 Firefox 记录配置。缺少记录时必须由用户在目标配置的扩展里发起同步。
        const auto previous = folder / L"last-profile";
        if (std::filesystem::exists(previous)) {
            auto id = readFile(previous);
            slot.previousProfile.assign(id.begin(), id.end());
        }
        slot.key.resize(32);
        if (BCryptGenRandom(nullptr, slot.key.data(), 32, BCRYPT_USE_SYSTEM_PREFERRED_RNG) < 0)
            throw Fault("生成浏览器邀请失败。");
        slot.deadline = GetTickCount64() + 10 * 60 * 1000;
        // 短期邀请只对该包可见，没有 web_accessible_resources。长期密钥仅在认证加密的响应中交付。
        writeText(extension / L"invitation.json", Json{{"invitation", base64(slot.key)}}.dump());
        slot.progress = BrowserProgress::waiting;
        // 安装说明只在向导的加载步骤展示，已安装扩展的直连流程无需再次安装。
        slot.status = L"等待扩展连接";
        return extension;
    } catch (...) {
        clear(index);
        slot.status = L"连接未完成";
        throw;
    }
}

Bytes BrowserSetup::invitation(size_t index) {
    expire();
    const auto& key = slots_.at(index).key;
    if (key.empty()) throw Fault("请在 Gsync 中重新连接此浏览器。");
    return key;
}

void BrowserSetup::claim(size_t index, const std::string& installation) {
    expire();
    auto& slot = slots_.at(index);
    if (slot.key.empty() || installation.empty()) throw Fault("浏览器邀请已失效。");
    if (!slot.claimant.empty() && slot.claimant != installation) throw Fault("此邀请已由另一个浏览器配置领取。");
    slot.claimant = installation;
    slot.progress = BrowserProgress::paired;
    slot.status = L"已配对 · 等待同步";
}

void BrowserSetup::connected(size_t index, std::string_view installation) {
    auto& slot = slots_.at(index);
    expire();
    slot.hasSynced = true;
    if (slot.key.empty()) {
        slot.status = L"已连接";
        return;
    }
    const bool claimed = !slot.claimant.empty() && slot.claimant == installation;
    const bool resumed = slot.resuming && slot.claimant.empty() && !installation.empty() && installation == slot.previousProfile;
    if (!claimed && !resumed) {
        if (slot.claimant.empty()) slot.status = L"已连接 · 可添加配置";
        return;
    }
    // 仅保存已领取邀请并完成同步的配置标识，里面没有授权密钥。每次重连仍须使用当前保险库密钥完成同步。
    if (claimed && installation != slot.previousProfile)
        writeText(directory(index) / L"last-profile", slot.claimant);
    clear(index);
    slots_[index].progress = BrowserProgress::synced;
    slots_[index].status = L"已连接";
}

bool BrowserSetup::setDirect(size_t index, bool direct) {
    auto& slot = slots_.at(index);
    slot.resuming = direct && slot.progress == BrowserProgress::waiting && !slot.previousProfile.empty();
    return slot.resuming;
}

void BrowserSetup::clear(size_t index) {
    auto& slot = slots_.at(index);
    if (!slot.key.empty()) {
        SecureZeroMemory(slot.key.data(), slot.key.size());
        slot.key.clear();
        DeleteFileW((directory(index) / L"extension" / L"invitation.json").c_str());
    }
    slot.deadline = 0;
    slot.claimant.clear();
    slot.previousProfile.clear();
    slot.resuming = false;
    slot.progress = BrowserProgress::idle;
}

bool BrowserSetup::expire(ULONGLONG now) {
    bool changed = false;
    for (size_t i = 0; i < slots_.size(); ++i) {
        if (slots_[i].deadline && now >= slots_[i].deadline) {
            clear(i);
            slots_[i].progress = BrowserProgress::expired;
            slots_[i].status = slots_[i].hasSynced ? L"已连接" : L"邀请已过期，请重新连接";
            changed = true;
        }
    }
    return changed;
}

void BrowserSetup::reset() {
    for (size_t i = 0; i < slots_.size(); ++i) {
        clear(i);
        slots_[i].hasSynced = false;
        slots_[i].status = L"等待扩展连接";
    }
}
BrowserSetup::~BrowserSetup() {
    for (size_t i = 0; i < slots_.size(); ++i) clear(i);
}
}
