// 持久密钥只交由 Windows Hello 的 Passport 提供程序管理，禁止退回无交互的本机解密。
#include "passport_key.hpp"
#include "login_actions.hpp"
#include <cstdio>
#include <ncrypt.h>
#include <sddl.h>

namespace pb::passport {
namespace {
// MinGW 未提供这些 Passport 名称。仅接受要求每次授权的缓存策略，不接受系统默认值。
constexpr auto providerName = L"Microsoft Passport Key Storage Provider";
constexpr auto cacheType = L"NgcCacheType";
constexpr auto requireGesture = L"PinCacheIsGestureRequired";
constexpr DWORD mandatory = 1;
constexpr DWORD rsaBytes = 256;

void check(SECURITY_STATUS status, const char* message) {
    if (status == ERROR_SUCCESS) return;
    if (status == NTE_USER_CANCELLED || status == HRESULT_FROM_WIN32(ERROR_CANCELLED) || status == ERROR_CANCELLED)
        throw Fault("已取消 Windows Hello 验证。");
    char code[16]{};
    std::snprintf(code, sizeof(code), " (0x%08lX)", static_cast<unsigned long>(status));
    throw Fault(std::string(message) + code);
}

// Passport 要求以当前用户 SID 限定名称。调用方只能传入派生的摘要，不能指定系统中的任意密钥。
std::wstring keyName(const std::wstring& id) {
    if (id.size() != 64 || id.find_first_not_of(L"0123456789abcdef") != std::wstring::npos)
        throw Fault("Windows Hello 授权标识无效。");
    alignas(TOKEN_USER) BYTE buffer[sizeof(TOKEN_USER) + SECURITY_MAX_SID_SIZE]{};
    DWORD size{};
    HANDLE token{};
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token))
        throw Fault("无法读取当前 Windows 账号。");
    const auto ok = GetTokenInformation(token, TokenUser, buffer, sizeof(buffer), &size);
    CloseHandle(token);
    LPWSTR sid{};
    if (!ok || !ConvertSidToStringSidW(reinterpret_cast<TOKEN_USER*>(buffer)->User.Sid, &sid))
        throw Fault("无法识别当前 Windows 账号。");
    std::unique_ptr<wchar_t, decltype(&LocalFree)> release(sid, LocalFree);
    return std::wstring(sid) + L"//Gsync//" + id;
}

struct Key {
    NCRYPT_PROV_HANDLE provider{};
    NCRYPT_KEY_HANDLE key{};
    Key() {
        check(NCryptOpenStorageProvider(&provider, providerName, 0), "无法使用 Windows Hello 密钥服务。");
    }
    Key(const Key&) = delete;
    ~Key() {
        if (key) NCryptFreeObject(key);
        if (provider) NCryptFreeObject(provider);
    }
    void set(const wchar_t* property, void* data, DWORD size) const {
        check(NCryptSetProperty(key, property, static_cast<BYTE*>(data), size, 0),
              "无法设置 Windows Hello 密钥保护。");
    }
    void number(const wchar_t* property, DWORD value) const { set(property, &value, sizeof(value)); }
    DWORD read(const wchar_t* property) const {
        DWORD value{}, size{};
        check(NCryptGetProperty(key, property, reinterpret_cast<BYTE*>(&value), sizeof(value), &size, 0),
              "无法检查 Windows Hello 密钥保护。");
        if (size != sizeof(value)) throw Fault("无法识别 Windows Hello 密钥保护。");
        return value;
    }
    void prompt(HWND window, std::wstring reason) const {
        if (!IsWindow(window)) throw Fault("无法定位 Windows Hello 验证窗口，请重试。");
        set(NCRYPT_WINDOW_HANDLE_PROPERTY, &window, sizeof(window));
        set(NCRYPT_USE_CONTEXT_PROPERTY, reason.data(), DWORD((reason.size() + 1) * sizeof(wchar_t)));
    }
    void verifyPolicy() const {
        // 拒绝可导入其他密钥或允许复用缓存的容器，创建和重新打开后均检查。
        constexpr DWORD allowImport = 8;
        const auto usage = read(NCRYPT_KEY_USAGE_PROPERTY);
        if (!(usage & NCRYPT_ALLOW_DECRYPT_FLAG) || (usage & allowImport) || read(cacheType) != mandatory)
            throw Fault("系统未提供逐次验证保护，请使用主密码。");
    }
    void remove() {
        check(NCryptDeleteKey(key, NCRYPT_SILENT_FLAG), "无法删除此保险库的 Windows Hello 密钥。");
        key = 0; // 删除成功时 Windows 已释放句柄。
    }
};
}

Bytes wrap(const std::wstring& id, HWND owner, Bytes vaultKey) {
    ui::WipeBuffer clear{vaultKey};
    if (vaultKey.size() != 32) throw Fault("保险库密钥无效。");
    Key value;
    // 不允许覆盖已有私钥。FinalizeKey 由 Passport 弹出系统确认，避免再请求一次独立的 PIN。
    check(NCryptCreatePersistedKey(value.provider, &value.key, NCRYPT_RSA_ALGORITHM, keyName(id).c_str(), 0, 0),
          "无法为此保险库创建 Windows Hello 密钥。");
    value.number(NCRYPT_LENGTH_PROPERTY, rsaBytes * 8);
    value.number(NCRYPT_KEY_USAGE_PROPERTY, NCRYPT_ALLOW_DECRYPT_FLAG | NCRYPT_ALLOW_SIGNING_FLAG);
    value.number(cacheType, mandatory);
    value.prompt(owner, L"为此 Gsync 保险库启用 Windows Hello");
    check(NCryptFinalizeKey(value.key, 0), "无法启用 Windows Hello，请检查登录选项。");
    try {
        value.verifyPolicy();
        Bytes sealed(rsaBytes);
        DWORD size{};
        check(NCryptEncrypt(value.key, vaultKey.data(), DWORD(vaultKey.size()), nullptr, sealed.data(),
                            DWORD(sealed.size()), &size, NCRYPT_PAD_PKCS1_FLAG), "无法保护保险库密钥。");
        if (size != rsaBytes) throw Fault("Windows Hello 密文长度无效。");
        return sealed;
    } catch (...) {
        value.remove();
        throw;
    }
}

void unwrap(const std::wstring& id, HWND owner, const Bytes& sealed, const std::function<void(const Bytes&)>& use) {
    if (sealed.size() != rsaBytes) throw Fault("Windows Hello 授权无效，请使用主密码。");
    Key value;
    check(NCryptOpenKey(value.provider, &value.key, keyName(id).c_str(), 0, 0),
          "此 Windows Hello 授权已不可用，请用主密码解锁并重新启用。");
    value.verifyPolicy();
    value.prompt(owner, L"解锁此 Gsync 保险库");
    value.number(requireGesture, 1);
    // 只发起一次私钥操作，避免长度探测产生第二次系统提示。缓冲区随回调结束擦除。
    Bytes clear(rsaBytes);
    ui::WipeBuffer wipe{clear};
    DWORD size{};
    check(NCryptDecrypt(value.key, const_cast<BYTE*>(sealed.data()), DWORD(sealed.size()), nullptr, clear.data(),
                        DWORD(clear.size()), &size, NCRYPT_PAD_PKCS1_FLAG), "Windows Hello 解锁失败，请使用主密码。");
    if (size != 32) throw Fault("Windows Hello 解锁材料无效，请使用主密码。");
    SecureZeroMemory(clear.data() + size, clear.size() - size);
    clear.resize(size);
    use(clear);
}

void erase(const std::wstring& id) {
    Key value;
    const auto status = NCryptOpenKey(value.provider, &value.key, keyName(id).c_str(), 0, NCRYPT_SILENT_FLAG);
    if (status == NTE_BAD_KEYSET || status == NTE_NO_KEY || status == NTE_NOT_FOUND) return;
    check(status, "无法访问此保险库的 Windows Hello 密钥。");
    value.remove();
}
}
