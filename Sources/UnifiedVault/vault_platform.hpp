#pragma once
// 密码学随机数、派生及文件发布依赖系统实现，数据库事务和远端协议在两个平台共用。
#include "vault_store.hpp"
#ifdef _WIN32
#include <windows.h>
#include <bcrypt.h>
#endif
namespace pb {
inline std::string pathUTF8(const Path& path) {
    auto value=path.u8string();
    return std::string(value.begin(),value.end());
}
#ifdef _WIN32
inline void secureClear(void* data,size_t length) { if(length) SecureZeroMemory(data,length); }
inline void reserveNew(const Path& path) {
    HANDLE file=CreateFileW(path.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
    if(file==INVALID_HANDLE_VALUE) throw Fault("无法在所选目录新建保险库。");
    CloseHandle(file);
}
inline bool publishFile(const Path& source,const Path& target,bool replace) {
    return MoveFileExW(source.c_str(),target.c_str(),MOVEFILE_WRITE_THROUGH|(replace?MOVEFILE_REPLACE_EXISTING:0))!=0;
}
inline Bytes randomBytes(size_t length) {
    Bytes out(length);
    if(BCryptGenRandom(nullptr,out.data(),static_cast<ULONG>(out.size()),BCRYPT_USE_SYSTEM_PREFERRED_RNG)<0) throw Fault("系统随机数不可用。");
    return out;
}
inline Bytes passwordKey(std::string_view password, const Bytes& salt) {
    if(password.empty() || password.size()>65536) throw Fault("请输入有效的保险库主密码。");
    BCRYPT_ALG_HANDLE provider{};
    if(BCryptOpenAlgorithmProvider(&provider,BCRYPT_SHA512_ALGORITHM,nullptr,BCRYPT_ALG_HANDLE_HMAC_FLAG)<0) throw Fault("系统密钥派生不可用。");
    Bytes out(32);
    auto status = BCryptDeriveKeyPBKDF2(provider, reinterpret_cast<PUCHAR>(const_cast<char*>(password.data())),
        static_cast<ULONG>(password.size()), const_cast<PUCHAR>(salt.data()), static_cast<ULONG>(salt.size()),
        256000, out.data(), static_cast<ULONG>(out.size()), 0);
    BCryptCloseAlgorithmProvider(provider, 0);
    if(status<0) throw Fault("无法派生保险库密钥。");
    return out;
}
#else
void secureClear(void*,size_t);
Bytes randomBytes(size_t length);
Bytes passwordKey(std::string_view password,const Bytes& salt);
void reserveNew(const Path& path);
bool publishFile(const Path& source,const Path& target,bool replace);
const char* appleSchema();
#endif
// 恢复密钥固定为 32 字节的规范 Base64。外形只能决定尝试次序，不能决定凭据是否有效。
inline bool recoveryCandidate(std::string_view value) {
    constexpr std::string_view alphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    return value.size() == 44 && value.back() == '=' &&
           value.substr(0, 43).find_first_not_of(alphabet) == std::string_view::npos &&
           alphabet.find(value[42]) % 4 == 0;
}
// 两端均派生 32 字节。完整比较候选材料后立即擦除，不暴露错误位置。
inline void verifyDerivedKey(Bytes candidate,const Bytes& expected) {
    unsigned difference=0;
    const bool valid=candidate.size()==32 && expected.size()==32;
    if(valid) for(size_t i=0;i<candidate.size();++i) difference|=candidate[i]^expected[i];
    secureClear(candidate.data(),candidate.size());
    if(!valid || difference!=0) throw Fault("主密码不正确。");
}

}
