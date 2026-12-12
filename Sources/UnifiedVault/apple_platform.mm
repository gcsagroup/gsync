// Darwin 的密钥派生、系统随机数和原子发布。AES-GCM 通过进程内 ABI 调用 CryptoKit。
// Darwin 的 C11 边界检查接口需要在首次引入系统头文件前启用。
#define __STDC_WANT_LIB_EXT1__ 1
#include <string.h>
#include "vault_platform.hpp"
#include "include/UnifiedVault.h"
#include "bookmark_roots.hpp"
#import <Foundation/Foundation.h>
#import <CommonCrypto/CommonCrypto.h>
#import <Security/Security.h>
#include <fcntl.h>
#include <unistd.h>
#include <stdio.h>

namespace pb {
namespace {
std::string schema;
PBCrypt cipher{};
std::once_flag configured;
Bytes derive(std::string_view password,const Bytes& salt,CCPseudoRandomAlgorithm prf,unsigned rounds) {
    if(password.empty() || password.size()>65536) throw Fault("请输入有效的保险库主密码。");
    Bytes out(32);
    if(CCKeyDerivationPBKDF(kCCPBKDF2,password.data(),password.size(),salt.data(),salt.size(),prf,rounds,out.data(),out.size())!=kCCSuccess)
        throw Fault("密钥派生失败。");
    return out;
}
Bytes crypt(bool seal,const Bytes& key,Bytes input,std::string_view aad) {
    struct Clear { Bytes& bytes; ~Clear(){secureClear(bytes.data(),bytes.size());} } wipe{input};
    if(!cipher || key.size()!=32 || (!seal && input.size()<28)) throw Fault("无效的认证密文。");
    Bytes out(seal?input.size()+28:input.size()-28);
    if(!cipher(seal,key.data(),input.data(),input.size(),std::string(aad).c_str(),out.data(),out.size())) {
        secureClear(out.data(),out.size());
        if (!seal) throw KeyRejected("主密码错误或远端块认证失败。");
        throw Fault("远端块加密失败。");
    }
    return out;
}
}
extern "C" void pb_configure(const char* sql,PBCrypt crypto) {
    std::call_once(configured,[&]{schema=sql; cipher=crypto;});
}
const char* appleSchema(){ return schema.c_str(); }
void secureClear(void* bytes,size_t size){ if(size) memset_s(bytes,size,0,size); }
Bytes randomBytes(size_t length) {
    Bytes result(length);
    if(SecRandomCopyBytes(kSecRandomDefault,length,result.data())!=errSecSuccess) throw Fault("系统随机数不可用。");
    return result;
}
Bytes sha256(const Bytes& data) {
    Bytes hash(CC_SHA256_DIGEST_LENGTH);
    CC_SHA256(data.data(),static_cast<CC_LONG>(data.size()),hash.data()); return hash;
}
Bytes passwordKey(std::string_view password,const Bytes& salt){ return derive(password,salt,kCCPRFHmacAlgSHA512,256000); }
Bytes remotePasswordKey(std::string_view password,const Bytes& salt){ return derive(password,salt,kCCPRFHmacAlgSHA256,600000); }
Bytes encryptAuthenticated(const Bytes& key,Bytes data,std::string_view ctx){return crypt(true,key,std::move(data),ctx);}
Bytes decryptAuthenticated(const Bytes& key,Bytes data,std::string_view ctx){return crypt(false,key,std::move(data),ctx);}
void reserveNew(const Path& path) {
    int fd=open(path.c_str(),O_CREAT|O_EXCL|O_WRONLY|O_CLOEXEC,0600);
    if(fd<0) throw Fault("所选目录无法创建保险库。");
    close(fd);
}
bool publishFile(const Path& from,const Path& to,bool replace) {
    return replace ? rename(from.c_str(),to.c_str())==0 : renamex_np(from.c_str(),to.c_str(),RENAME_EXCL)==0;
}
std::string base64(const Bytes& value) {
    NSData* data=[NSData dataWithBytes:value.data() length:value.size()];
    return [data base64EncodedStringWithOptions:0].UTF8String;
}
Bytes decode64(std::string_view value) {
    NSData* data=[[NSData alloc] initWithBase64EncodedString:@(std::string(value).c_str()) options:0];
    if(!data) throw Fault("无效的二进制字段。");
    Bytes out(data.length); if(data.length) [data getBytes:out.data() length:out.size()]; return out;
}
std::string credentialOrigin(std::string_view address) {
    NSURLComponents* u=[NSURLComponents componentsWithString:@(std::string(address).c_str())];
    if(![u.scheme.lowercaseString isEqualToString:@"https"] || !u.host.length || u.user || u.password) return {};
    std::string host=u.host.lowercaseString.UTF8String;
    if(host.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789.-:[]")!=host.npos) return {};
    if(host.find(':')!=host.npos && host.front()!='[') host="["+host+"]";
    NSInteger port=u.port ? u.port.integerValue:443;
    if(port<1 || port>65535) return {};
    return "https://"+host+(port==443?"":":"+std::to_string(port));
}
std::string appleUUID(){ return NSUUID.UUID.UUIDString.lowercaseString.UTF8String; }
}
