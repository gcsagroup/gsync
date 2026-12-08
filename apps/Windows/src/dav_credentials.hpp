#pragma once
// Windows 凭据管理器只按远端地址保存用户明确授权的 WebDAV 账号。保险库主密码不进入此接口。
#include "vault.hpp"
#include <windows.h>
#include <wincred.h>
namespace pb {
struct DavCredentials {
    std::wstring user, password;
    ~DavCredentials() { if (!password.empty()) SecureZeroMemory(password.data(), password.size()*sizeof(wchar_t)); }
};
inline std::wstring credentialTarget(std::wstring_view address) {
    auto text = utf8(address);
    return L"PBsync/WebDAV/" + wide(base64(sha256(Bytes(text.begin(),text.end()))));
}
inline std::shared_ptr<DavCredentials> rememberedAccess(std::wstring_view address) {
    PCREDENTIALW raw{};
    if (!CredReadW(credentialTarget(address).c_str(), CRED_TYPE_GENERIC, 0, &raw)) return {};
    struct Release { PCREDENTIALW p; ~Release() {
        if (p->CredentialBlob) SecureZeroMemory(p->CredentialBlob,p->CredentialBlobSize);
        CredFree(p);
    } } release{raw};
    auto value = std::make_shared<DavCredentials>();
    if (raw->UserName) value->user = raw->UserName;
    if (raw->CredentialBlobSize % sizeof(wchar_t)) throw Fault("已保存的 WebDAV 凭据无效。");
    if (raw->CredentialBlobSize) value->password.assign(reinterpret_cast<const wchar_t*>(raw->CredentialBlob),raw->CredentialBlobSize/sizeof(wchar_t));
    return value;
}
inline bool saveAccess(std::wstring_view address, const DavCredentials& access, bool remember) {
    auto target = credentialTarget(address);
    if (!remember) return CredDeleteW(target.c_str(), CRED_TYPE_GENERIC, 0) || GetLastError() == ERROR_NOT_FOUND;
    if (access.password.size() > CRED_MAX_CREDENTIAL_BLOB_SIZE / sizeof(wchar_t)) return false;
    CREDENTIALW entry{};
    entry.Type = CRED_TYPE_GENERIC;
    entry.TargetName = target.data();
    entry.UserName = const_cast<wchar_t*>(access.user.c_str());
    entry.CredentialBlob = reinterpret_cast<LPBYTE>(const_cast<wchar_t*>(access.password.data()));
    entry.CredentialBlobSize = static_cast<DWORD>(access.password.size()*sizeof(wchar_t));
    entry.Persist = CRED_PERSIST_LOCAL_MACHINE;
    return CredWriteW(&entry,0) != FALSE;
}
}
