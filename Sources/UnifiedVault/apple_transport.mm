// Apple WebDAV 仅在后台会话内存中收发密文。重定向、凭据库、Cookie 和下载到文件一律禁用。
#include "vault_transport.hpp"
#import <Foundation/Foundation.h>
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

namespace pb {
class AppleDAV final : public VaultTransport {
    NSURL* base_;
    NSString* authorization_;
    NSURLSession* session_;
    PBTransfer* receiver_;
    std::mutex exchange_;
public:
    AppleDAV(const char* address,const char* user,const char* password) {
        NSURLComponents* url=[NSURLComponents componentsWithString:@(address)];
        bool local=[@[@"127.0.0.1",@"localhost",@"[::1]",@"::1"] containsObject:url.host.lowercaseString];
        if(!url.host.length || url.user || url.password || url.query || url.fragment ||
           !([url.scheme.lowercaseString isEqualToString:@"https"] || (local && [url.scheme.lowercaseString isEqualToString:@"http"])))
            throw Fault("请输入 HTTPS WebDAV 目录或本机回环地址。");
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
private:
    ObjectResponse request(std::string_view name,const Bytes* data,std::string_view tag) { @autoreleasepool {
        if(name!="manifest.pbv" && (name.size()!=68 || !name.ends_with(".pbo") ||
           name.substr(0,64).find_first_not_of("0123456789abcdef")!=name.npos)) throw Fault("远端对象名无效。");
        // 每次请求等到 didComplete 后才重置接收器，响应正文不会串到下一个对象。
        std::lock_guard guard(exchange_);
        PBTransfer* receiver=receiver_;
        receiver.bytes=[NSMutableData data]; receiver.response=nil; receiver.failure=nil;
        receiver.finished=dispatch_semaphore_create(0);
        NSMutableURLRequest* req=[NSMutableURLRequest requestWithURL:[base_ URLByAppendingPathComponent:@(std::string(name).c_str())]];
        [req setValue:authorization_ forHTTPHeaderField:@"Authorization"]; [req setValue:@"no-store" forHTTPHeaderField:@"Cache-Control"];
        if(data) { req.HTTPMethod=@"PUT"; req.HTTPBody=[NSData dataWithBytes:data->data() length:data->size()]; }
        if(!tag.empty() || data) [req setValue:tag.empty()?@"*":@(std::string(tag).c_str())
           forHTTPHeaderField:data && !tag.empty()?@"If-Match":@"If-None-Match"];
        [[session_ dataTaskWithRequest:req] resume]; dispatch_semaphore_wait(receiver.finished,DISPATCH_TIME_FOREVER);
        if(receiver.failure || !receiver.response) throw Fault("WebDAV 连接中断。");
        ObjectResponse r{}; r.code=receiver.response.statusCode; r.data.resize(receiver.bytes.length);
        if(!r.data.empty()) [receiver.bytes getBytes:r.data.data() length:r.data.size()];
        NSString* etag=[receiver.response valueForHTTPHeaderField:@"ETag"];
        if(etag.length>=2 && [etag hasPrefix:@"\""] && [etag hasSuffix:@"\""] && etag.length<=2048) r.etag=etag.UTF8String;
        return r;
    } }
};
std::shared_ptr<VaultTransport> appleDAV(const char* url,const char* user,const char* login) {
    return std::make_shared<AppleDAV>(url,user,login);
}
}
