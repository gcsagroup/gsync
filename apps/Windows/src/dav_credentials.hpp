#pragma once
// 仅按地址读取 Gsync 已获授权保存的 WebDAV 账号。新连接的凭据仅用于本次会话。
#include "vault.hpp"
#include <windows.h>
#include <wincred.h>
namespace pb {
struct DavCredentials {
    std::wstring user, password;
    ~DavCredentials() { if (!password.empty()) SecureZeroMemory(password.data(), password.size()*sizeof(wchar_t)); }
};
// 使用独立的凭据命名空间，不能把其他产品的登录信息发往同名地址。
inline std::wstring credentialTarget(std::wstring_view address) {
    auto text = utf8(address);
    return L"Gsync/WebDAV/" + wide(base64(sha256(Bytes(text.begin(),text.end()))));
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
}
