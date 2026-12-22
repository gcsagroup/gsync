// Apple WebDAV 仅在后台会话内存中收发密文。重定向、凭据库、Cookie 和下载到文件一律禁用。
#include "vault_transport.hpp"
#include "vault_wire.hpp"
#include "include/UnifiedVault.h"
#import <Foundation/Foundation.h>
#include <TargetConditionals.h>
#include <arpa/inet.h>
#include <cstring>
@interface PBTransfer : NSObject <NSURLSessionDataDelegate>
@property(nonatomic,strong) NSMutableData* bytes;
@property(nonatomic,strong) NSHTTPURLResponse* response;
@property(nonatomic,strong) NSError* failure;
@property(nonatomic,strong) dispatch_semaphore_t finished;
@end
@implementation PBTransfer
- (void)URLSession:(NSURLSession*)session task:(NSURLSessionTask*)task willPerformHTTPRedirection:(NSHTTPURLResponse*)response
        newRequest:(NSURLRequest*)request completionHandler:(void (^)(NSURLRequest*))done { done(nil); }
- (void)URLSession:(NSURLSession*)session dataTask:(NSURLSessionDataTask*)task didReceiveResponse:(NSURLResponse*)response
        completionHandler:(void (^)(NSURLSessionResponseDisposition))done {
    self.response=(NSHTTPURLResponse*)response;
    done(response.expectedContentLength>2097152?NSURLSessionResponseCancel:NSURLSessionResponseAllow);
}
- (void)URLSession:(NSURLSession*)session dataTask:(NSURLSessionDataTask*)task didReceiveData:(NSData*)data {
    if(self.bytes.length+data.length>2097152) { [task cancel]; return; }
    [self.bytes appendData:data];
}
- (void)URLSession:(NSURLSession*)session task:(NSURLSessionTask*)task didCompleteWithError:(NSError*)error {
    self.failure=error; dispatch_semaphore_signal(self.finished);
}
@end

// Depth:1 必须只返回目标集合本身。相对链接仅用于核对身份，永远不跟随服务端提供的地址。
@interface PBDirectory : NSObject <NSXMLParserDelegate>
@property(nonatomic,strong) NSURL* root;
@property(nonatomic,strong) NSMutableString* text;
@property(nonatomic) NSUInteger depth, responses, links;
@property(nonatomic) BOOL collection, success, matched;
@end
@implementation PBDirectory
- (void)parser:(NSXMLParser*)parser didStartElement:(NSString*)name namespaceURI:(NSString*)ns
 qualifiedName:(NSString*)qualified attributes:(NSDictionary*)attributes {
    BOOL dav=[ns isEqualToString:@"DAV:"];
    if(++_depth>32 || (_depth==1 && (!dav || ![name isEqualToString:@"multistatus"]))) { [parser abortParsing]; return; }
    if(!dav) return;
    if([name isEqualToString:@"response"] && ++_responses>1) [parser abortParsing];
    if([name isEqualToString:@"href"]) ++_links;
    if([name isEqualToString:@"collection"]) _collection=YES;
    self.text=[NSMutableString string];
}
- (void)parser:(NSXMLParser*)parser foundCharacters:(NSString*)string { [_text appendString:string]; }
- (void)parser:(NSXMLParser*)parser didEndElement:(NSString*)name namespaceURI:(NSString*)ns qualifiedName:(NSString*)qualified {
    --_depth;
    if(![ns isEqualToString:@"DAV:"]) return;
    if([name isEqualToString:@"href"]) {
        NSString* value=[_text stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceAndNewlineCharacterSet];
        _matched=value.length && [[[NSURL URLWithString:value relativeToURL:_root] absoluteURL] isEqual:_root.absoluteURL];
    }
    if([name isEqualToString:@"status"] && [_text containsString:@" 200 "]) _success=YES;
}
@end

namespace pb {
// 明文只允许本机回环和 iOS 的私网 IPv4 字面量。不能依赖 DNS 解析结果或重定向决定凭据去向。
static bool allowsHttp(NSString* host) {
    if ([@[@"127.0.0.1", @"localhost", @"[::1]", @"::1"] containsObject:host.lowercaseString]) return true;
#if TARGET_OS_IOS
    in_addr ip{};
    const char* literal = host.UTF8String;
    if (!literal || std::strlen(literal) != host.length || inet_pton(AF_INET, literal, &ip) != 1) return false;
    const auto value = ntohl(ip.s_addr);
    const auto first = value >> 24, second = (value >> 16) & 0xff;
    return first == 10 || (first == 172 && second >= 16 && second <= 31) || (first == 192 && second == 168);
#else
    return false;
#endif
}

class AppleDAV final : public VaultTransport {
    NSURL* base_;
    NSString* authorization_;
    NSURLSession* session_;
    PBTransfer* receiver_;
    std::mutex exchange_;
public:
    AppleDAV(const char* address,const char* user,const char* password) {
        NSURLComponents* url=[NSURLComponents componentsWithString:@(address)];
        const bool http = [url.scheme.lowercaseString isEqualToString:@"http"];
        if (!url.URL || !url.host.length || url.user || url.password || url.query || url.fragment ||
            !(http || [url.scheme.lowercaseString isEqualToString:@"https"])) {
#if TARGET_OS_IOS
            throw Fault("请输入完整的服务器地址，包含 https:// 或 http://。");
#else
            throw Fault("请输入以 https:// 开头的服务器地址。");
#endif
        }
        if (http && !allowsHttp(url.host)) {
#if TARGET_OS_IOS
            throw Fault("HTTP 仅支持局域网 IP 地址，其他地址请使用 HTTPS。");
#else
            throw Fault("请输入以 https:// 开头的服务器地址。");
#endif
        }
        base_=url.URL;
        NSData* auth=[[@(user) stringByAppendingFormat:@":%@",@(password)] dataUsingEncoding:NSUTF8StringEncoding];
        authorization_=[@"Basic " stringByAppendingString:[auth base64EncodedStringWithOptions:0]];
        // 同一保险库的连续索引和分块请求共享连接池。缓存和凭据均由此短期会话单独控制。
        NSURLSessionConfiguration* config=[NSURLSessionConfiguration ephemeralSessionConfiguration];
        config.URLCache=nil; config.HTTPCookieStorage=nil; config.URLCredentialStorage=nil;
        config.requestCachePolicy=NSURLRequestReloadIgnoringLocalCacheData;
        config.timeoutIntervalForRequest=30; config.timeoutIntervalForResource=90;
        receiver_=[PBTransfer new];
        session_=[NSURLSession sessionWithConfiguration:config delegate:receiver_ delegateQueue:nil];
    }
    ~AppleDAV() override { [session_ invalidateAndCancel]; }
    ObjectResponse fetch(std::string_view name,std::string_view tag) override { return request(name,nullptr,tag); }
    ObjectResponse publish(std::string_view name,const Bytes& data,std::string_view tag) override { return request(name,&data,tag); }
    // 清单缺失不代表目录为空。只接受有界 UTF-8 响应，禁用实体和外部资源。
    void requireEmpty() { @autoreleasepool {
        auto result=request("",nullptr,{});
        NSData* data=[NSData dataWithBytes:result.data.data() length:result.data.size()];
        NSString* xml=[[NSString alloc] initWithData:data encoding:NSUTF8StringEncoding];
        if(result.code!=207 || !xml || [xml containsString:@"<!DOCTYPE"])
            throw Fault("无法确认目录为空，请检查服务器地址和访问权限。");
        NSXMLParser* parser=[[NSXMLParser alloc] initWithData:data];
        PBDirectory* directory=[PBDirectory new];
        directory.root=base_;
        parser.delegate=directory;
        parser.shouldProcessNamespaces=YES;
        parser.shouldResolveExternalEntities=NO;
        if(![parser parse] || directory.responses!=1 || directory.links!=1 || !directory.matched ||
           !directory.collection || !directory.success || directory.depth)
            throw Fault("请选择空目录或存有同一保险库的目录。");
    } }
private:
    ObjectResponse request(std::string_view name,const Bytes* data,std::string_view tag) { @autoreleasepool {
        if(!name.empty() && name!="manifest.pbv" && (name.size()!=68 || !name.ends_with(".pbo") ||
           name.substr(0,64).find_first_not_of("0123456789abcdef")!=name.npos)) throw Fault("远端对象名无效。");
        // 每次请求等到 didComplete 后才重置接收器，响应正文不会串到下一个对象。
        std::lock_guard guard(exchange_);
        PBTransfer* receiver=receiver_;
        receiver.bytes=[NSMutableData data]; receiver.response=nil; receiver.failure=nil;
        receiver.finished=dispatch_semaphore_create(0);
        NSURL* target=name.empty()?base_:[base_ URLByAppendingPathComponent:@(std::string(name).c_str())];
        NSMutableURLRequest* req=[NSMutableURLRequest requestWithURL:target];
        if(name.empty()) {
            req.HTTPMethod=@"PROPFIND";
            [req setValue:@"1" forHTTPHeaderField:@"Depth"];
            [req setValue:@"application/xml; charset=utf-8" forHTTPHeaderField:@"Content-Type"];
            req.HTTPBody=[@"<d:propfind xmlns:d='DAV:'><d:prop><d:resourcetype/></d:prop></d:propfind>" dataUsingEncoding:NSUTF8StringEncoding];
        }
        [req setValue:authorization_ forHTTPHeaderField:@"Authorization"]; [req setValue:@"no-store" forHTTPHeaderField:@"Cache-Control"];
        if(data) { req.HTTPMethod=@"PUT"; req.HTTPBody=[NSData dataWithBytes:data->data() length:data->size()]; }
        if(!tag.empty() || data) [req setValue:tag.empty()?@"*":@(std::string(tag).c_str())
           forHTTPHeaderField:data && !tag.empty()?@"If-Match":@"If-None-Match"];
        [[session_ dataTaskWithRequest:req] resume]; dispatch_semaphore_wait(receiver.finished,DISPATCH_TIME_FOREVER);
        if(receiver.failure || !receiver.response) throw Fault("与服务器的连接已中断。");
        ObjectResponse r{}; r.code=receiver.response.statusCode; r.data.resize(receiver.bytes.length);
        if(!r.data.empty()) [receiver.bytes getBytes:r.data.data() length:r.data.size()];
        NSString* etag=[receiver.response valueForHTTPHeaderField:@"ETag"];
        if(etag.length>=2 && [etag hasPrefix:@"\""] && [etag hasSuffix:@"\""] && etag.length<=2048) r.etag=etag.UTF8String;
        return r;
    } }
};
// 只读探测用于决定下一步表单。正式合并仍须通过远端认证和解密后的身份检查。
bool appleInspect(const char* url,const char* user,const char* access,const std::string& id,PBCancelled cancelled) {
    AppleDAV dav(url,user,access);
    auto result=dav.fetch("manifest.pbv",{});
    if(cancelled()) throw Fault("保险库已锁定。");
    if(result.code==200) {
        if(wire::decode(result.data).value("id",std::string{})!=id) throw Fault("该目录属于其他保险库，请更换目录。");
        return true;
    }
    if(result.code!=404) throw Fault("请检查服务器地址和访问权限。");
    dav.requireEmpty();
    return false;
}
std::shared_ptr<VaultTransport> appleDAV(const char* url,const char* user,const char* login) {
    return std::make_shared<AppleDAV>(url,user,login);
}
}
