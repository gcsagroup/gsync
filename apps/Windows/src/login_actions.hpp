#pragma once
// 密码条目使用系统随机源生成密码，只将校验过的网页地址交给默认浏览器。
#include "vault.hpp"
#include "vault_platform.hpp"
#include <winhttp.h>
#include <algorithm>

namespace pb::ui {
// 临时明文在正常返回和异常退出时都擦除，控件中的草稿由编辑页单独清理。
template<class Buffer> struct WipeBuffer {
    Buffer& value;
    ~WipeBuffer() { SecureZeroMemory(value.data(),value.size()*sizeof(typename Buffer::value_type)); }
};

// 字符表恰有 64 项，每个随机字节的低六位均匀选字。整组重抽保证四类字符都出现。
inline std::wstring generateLoginPassword() {
    constexpr std::wstring_view alphabet=L"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
    static_assert(alphabet.size()==64);
    std::wstring password(24,L' ');
    for (;;) {
        auto bytes=randomBytes(password.size());
        WipeBuffer eraseBytes{bytes};
        unsigned classes=0;
        for (size_t i=0;i<bytes.size();++i) {
            const auto n=bytes[i]&63;
            password[i]=alphabet[n];
            classes |= n<26 ? 1u : n<52 ? 2u : n<62 ? 4u : 8u;
        }
        if (classes==15) return password;
        SecureZeroMemory(password.data(),password.size()*sizeof(wchar_t));
    }
}

// 没有协议的域名默认使用 HTTPS。拒绝文件路径、其他协议及内嵌账号，避免系统外壳执行任意目标。
inline std::wstring loginWebsite(std::string_view value) {
    auto url=wide(value);
    if (url.empty() || url.find_first_of(L"\\\"<>")!=url.npos ||
        std::ranges::any_of(url,[](wchar_t c){return c<=L' ' || c==0x7f;})) return {};
    if (url.find(L"://")==url.npos) {
        auto host=url.substr(0,url.find_first_of(L"/?#:"));
        if (host!=L"localhost" && (host.empty() || host.front()==L'.' || host.back()==L'.' || host.find(L'.')==host.npos)) return {};
        url=L"https://"+url;
    }
    URL_COMPONENTS parts{};
    parts.dwStructSize=sizeof(parts);
    parts.dwHostNameLength=parts.dwUserNameLength=parts.dwPasswordLength=DWORD(-1);
    if (!WinHttpCrackUrl(url.c_str(),static_cast<DWORD>(url.size()),0,&parts) || !parts.dwHostNameLength ||
        parts.dwUserNameLength || parts.dwPasswordLength ||
        (parts.nScheme!=INTERNET_SCHEME_HTTP && parts.nScheme!=INTERNET_SCHEME_HTTPS)) return {};
    return url;
}
}
