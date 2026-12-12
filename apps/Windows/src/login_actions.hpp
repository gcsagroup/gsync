#pragma once
// 密码条目使用系统随机源生成密码，只将校验过的网页地址交给默认浏览器。
#include "vault.hpp"
#include "vault_platform.hpp"
#include <winhttp.h>
#include <algorithm>
#include <array>

namespace pb::ui {
// 临时明文在正常返回和异常退出时都擦除，控件中的草稿由编辑页单独清理。
template<class Buffer> struct WipeBuffer {
    Buffer& value;
    ~WipeBuffer() { SecureZeroMemory(value.data(),value.size()*sizeof(typename Buffer::value_type)); }
};

inline constexpr int minLoginLength=8, defaultLoginLength=24, maxLoginLength=64;
inline constexpr std::array<std::wstring_view,4> loginAlphabets{
    L"abcdefghijklmnopqrstuvwxyz", L"ABCDEFGHIJKLMNOPQRSTUVWXYZ", L"0123456789", L"!@#$%&*+-_=?.:"};
inline constexpr unsigned allLoginGroups=(1u<<loginAlphabets.size())-1;

// 用系统随机源采样，每个选中的字符集至少出现一次。拒绝不能均分字母表的随机字节，整组重抽缺少字符集的结果。
inline std::wstring generateLoginPassword(int length,unsigned groups) {
    if (length<minLoginLength || length>maxLoginLength || !groups || (groups & ~allLoginGroups))
        throw Fault("请选择有效的密码长度和字符类型。");
    std::vector<std::pair<wchar_t,unsigned>> alphabet;
    for (size_t i=0;i<loginAlphabets.size();++i) {
        const unsigned bit=1u<<i;
        if (groups & bit) for (wchar_t c : loginAlphabets[i]) alphabet.emplace_back(c,bit);
    }
    const auto limit=256-256%alphabet.size();
    std::array<wchar_t,maxLoginLength> candidate{};
    WipeBuffer clear{candidate};
    for (;;) {
        auto bytes=randomBytes(2*length);
        WipeBuffer eraseBytes{bytes};
        unsigned present=0;
        int count=0;
        for (auto byte : bytes) {
            if (byte>=limit) continue;
            auto [ch,bit]=alphabet[byte%alphabet.size()];
            candidate[count++]=ch;
            present|=bit;
            if (count==length) {
                if (present==groups) return {candidate.data(),static_cast<size_t>(length)};
                break;
            }
        }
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
