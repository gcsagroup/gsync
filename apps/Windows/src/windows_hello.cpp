// 在工作线程请求当前窗口的系统验证，并在验证通过后使用本进程保护的会话密钥。
#include "windows_hello.hpp"
#include <roapi.h>
#include <wincrypt.h>
#include <winstring.h>
// MinGW 14 将 boolean 与 BYTE 声明为同一类型，避免生成重复且未用到的 IReference。
#ifdef __MINGW32__
#define ____FIReference_1_boolean_INTERFACE_DEFINED__
#endif
#include <windows.security.credentials.ui.h>

// Windows 在系统 DLL 内实现此接口，声明必须有外部链接。匿名命名空间中的纯虚接口会被
// MinGW 的发布优化判为没有实现，导致显示验证窗口前直接调用纯虚函数。
#if __has_include(<userconsentverifierinterop.h>)
#include <userconsentverifierinterop.h>
#else
// MinGW 缺少此桌面接口头文件，按 Windows SDK 保留同一 IID、继承关系和方法签名。
MIDL_INTERFACE("39E050C3-4E74-441A-8DC0-B81104DF949C")
IUserConsentVerifierInterop : public IInspectable {
    virtual HRESULT STDMETHODCALLTYPE RequestVerificationForWindowAsync(
        HWND window, HSTRING message, REFIID resultInterface, void** operation) = 0;
};
__CRT_UUID_DECL(IUserConsentVerifierInterop, 0x39e050c3, 0x4e74, 0x441a, 0x8d, 0xc0, 0xb8, 0x11, 0x04, 0xdf, 0x94, 0x9c)
#endif

namespace pb {
namespace {
using namespace ABI::Windows::Foundation;
using namespace ABI::Windows::Security::Credentials::UI;

template<class I> struct ComRelease {
    void operator()(I* value) const { value->Release(); }
};
template<class I> using Com = std::unique_ptr<I, ComRelease<I>>;

struct Apartment {
    HRESULT status = RoInitialize(RO_INIT_MULTITHREADED);
    ~Apartment() { if (SUCCEEDED(status)) RoUninitialize(); }
};

constexpr auto missingDevice = "没有可用的 Windows Hello 验证方式。请在登录选项中检查 PIN、人脸或指纹设置。";
constexpr auto notConfigured = "当前账号尚未设置 Windows Hello。请先在登录选项中设置 PIN、人脸或指纹。";
constexpr auto policyDisabled = "系统策略已禁用 Windows Hello，请联系管理员。";
constexpr auto deviceBusy = "Windows Hello 正在使用中，请稍后重试。";
constexpr auto verificationCancelled = "已取消 Windows Hello 验证。";
constexpr auto systemFailure = "无法完成 Windows Hello 请求，请稍后重试。";

void checkCancellation(const std::atomic_bool* cancelled) {
    if (cancelled && cancelled->load()) throw Fault(verificationCancelled);
}

// WinRT 的 Verified 和 Available 都是零。只有完成并成功读取结果后才能解释枚举值。
template<class Result>
Result awaitResult(IAsyncOperation<Result>* raw, DWORD timeout, const std::atomic_bool* cancelled) {
    Com<IAsyncOperation<Result>> operation(raw);
    if (!operation) throw Fault(systemFailure);
    IAsyncInfo* rawInfo{};
    if (FAILED(operation->QueryInterface(IID_PPV_ARGS(&rawInfo)))) throw Fault(systemFailure);
    Com<IAsyncInfo> info(rawInfo);
    const auto started = GetTickCount64();
    AsyncStatus status{};
    for (;;) {
        if (FAILED(info->get_Status(&status))) throw Fault(systemFailure);
        if (status != Started) break;
        if ((cancelled && cancelled->load()) || GetTickCount64() - started >= timeout) {
            info->Cancel();
            checkCancellation(cancelled);
            throw Fault("Windows Hello 请求超时，请重试。");
        }
        Sleep(50);
    }
    checkCancellation(cancelled);
    if (status == Canceled) throw Fault(verificationCancelled);
    Result result{};
    if (status != Completed || FAILED(operation->GetResults(&result))) throw Fault(systemFailure);
    return result;
}

// 在当前线程的 WinRT 单元内获取桌面接口，不能将预检时的接口或可用状态缓存到下次验证。
Com<IUserConsentVerifierInterop> availableVerifier(const std::atomic_bool* cancelled) {
    checkCancellation(cancelled);
    constexpr wchar_t verifier[] = L"Windows.Security.Credentials.UI.UserConsentVerifier";
    HSTRING_HEADER classHeader{};
    HSTRING className{};
    if (FAILED(WindowsCreateStringReference(verifier, std::size(verifier) - 1, &classHeader, &className)))
        throw Fault(systemFailure);
    IUserConsentVerifierStatics* rawStatics{};
    if (FAILED(RoGetActivationFactory(className, IID_PPV_ARGS(&rawStatics)))) throw Fault(systemFailure);
    Com<IUserConsentVerifierStatics> statics(rawStatics);
    IAsyncOperation<UserConsentVerifierAvailability>* availability{};
    if (FAILED(statics->CheckAvailabilityAsync(&availability))) throw Fault(systemFailure);
    switch (awaitResult(availability, 5000, cancelled)) {
    case UserConsentVerifierAvailability_Available: break;
    case UserConsentVerifierAvailability_DeviceNotPresent: throw HelloSetupRequired(missingDevice);
    case UserConsentVerifierAvailability_NotConfiguredForUser: throw HelloSetupRequired(notConfigured);
    case UserConsentVerifierAvailability_DisabledByPolicy: throw Fault(policyDisabled);
    case UserConsentVerifierAvailability_DeviceBusy: throw Fault(deviceBusy);
    default: throw Fault(systemFailure);
    }
    IUserConsentVerifierInterop* rawConsent{};
    const auto hr = statics->QueryInterface(IID_PPV_ARGS(&rawConsent));
    if (hr == E_NOINTERFACE) throw Fault("当前系统不支持 Windows Hello 桌面验证，请使用 Windows 11 或更高版本。");
    if (FAILED(hr)) throw Fault(systemFailure);
    return Com<IUserConsentVerifierInterop>(rawConsent);
}
}

void checkWindowsHello(const std::atomic_bool* cancelled) {
    Apartment apartment;
    if (FAILED(apartment.status)) throw Fault(systemFailure);
    availableVerifier(cancelled);
}

void verifyWindowsHello(HWND window, const wchar_t* reason, const std::atomic_bool* cancelled) {
    checkCancellation(cancelled);
    if (!IsWindow(window)) throw Fault("无法定位 Windows Hello 验证窗口，请重试。");
    Apartment apartment;
    if (FAILED(apartment.status)) throw Fault(systemFailure);
    auto consent = availableVerifier(cancelled);
    HSTRING_HEADER reasonHeader{};
    HSTRING message{};
    if (FAILED(WindowsCreateStringReference(reason, static_cast<UINT32>(wcslen(reason)), &reasonHeader, &message)))
        throw Fault(systemFailure);
    using Operation = IAsyncOperation<UserConsentVerificationResult>;
    Operation* result{};
    checkCancellation(cancelled);
    if (FAILED(consent->RequestVerificationForWindowAsync(window, message, __uuidof(Operation),
                                                           reinterpret_cast<void**>(&result))))
        throw Fault("无法打开 Windows 安全验证窗口，请重试。");
    // 从检查到系统窗口完成期间，设备、策略或登录状态都可能改变。
    switch (awaitResult(result, 90000, cancelled)) {
    case UserConsentVerificationResult_Verified: checkCancellation(cancelled); return;
    case UserConsentVerificationResult_DeviceNotPresent: throw HelloSetupRequired(missingDevice);
    case UserConsentVerificationResult_NotConfiguredForUser: throw HelloSetupRequired(notConfigured);
    case UserConsentVerificationResult_DisabledByPolicy: throw Fault(policyDisabled);
    case UserConsentVerificationResult_DeviceBusy: throw Fault(deviceBusy);
    case UserConsentVerificationResult_RetriesExhausted: throw Fault("Windows Hello 验证失败次数过多，请稍后重试。");
    case UserConsentVerificationResult_Canceled: throw Fault(verificationCancelled);
    default: throw Fault(systemFailure);
    }
}

SessionUnlockKey::SessionUnlockKey(Bytes key) : protectedKey(std::move(key)) {
    if (protectedKey.size() == 32 &&
        CryptProtectMemory(protectedKey.data(), static_cast<DWORD>(protectedKey.size()), CRYPTPROTECTMEMORY_SAME_PROCESS)) {
        return;
    }
    SecureZeroMemory(protectedKey.data(), protectedKey.size());
    throw Fault("无法保存本次运行的 Windows Hello 解锁密钥。");
}

SessionUnlockKey::~SessionUnlockKey() { SecureZeroMemory(protectedKey.data(), protectedKey.size()); }

std::shared_ptr<Vault> SessionUnlockKey::openAfterVerification(HWND window, const Path& file, bool bookmarks,
                                                            const std::atomic_bool* cancelled) const {
    std::shared_ptr<Vault> result;
    withVerifiedKey(window, [&](const Bytes& key) { result = Vault::openWithDeviceKey(file, key, bookmarks); }, cancelled);
    return result;
}

void SessionUnlockKey::withVerifiedKey(HWND window, const std::function<void(const Bytes&)>& use,
                                       const std::atomic_bool* cancelled) const {
    verifyWindowsHello(window, L"解锁 Gsync 当前空间", cancelled);
    auto clear = protectedKey;
    struct Wipe { Bytes& data; ~Wipe() { SecureZeroMemory(data.data(), data.size()); } } wipe{clear};
    if (!CryptUnprotectMemory(clear.data(), static_cast<DWORD>(clear.size()), CRYPTPROTECTMEMORY_SAME_PROCESS)) {
        throw Fault("本次运行的解锁密钥不可用，请使用主密码。");
    }
    use(clear);
}
}
