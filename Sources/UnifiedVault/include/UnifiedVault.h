#pragma once
// Apple 客户端 ABI。每个句柄由串行会话拥有；输出缓冲区归调用方，使用 pb_release 擦除并释放。
#include <stdint.h>
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif
typedef struct PBVault PBVault;
typedef struct { unsigned char *data; size_t size; } PBBuffer;
// Swift CryptoKit 提供认证加解密。失败返回零，输出长度由调用端预先按 GCM 开销限定。
typedef int (*PBCrypt)(int,const unsigned char*,const unsigned char*,size_t,const char*,unsigned char*,size_t);
void pb_configure(const char *schema,PBCrypt crypt);
// 模式 0 自动验证主密码或恢复密钥，1 独占新建，2 仅用已知的原始密钥打开。
PBVault* pb_local(const char *path,const char *password,int create,PBBuffer *error);
PBVault* pb_remote(const char *url,const char *user,const char *access,const char *password,int create,PBBuffer *error);
// 仅在 ABI 边界传递内存 JSON，持久化和网络对象统一使用 SQLCipher 和二进制 Value。
int pb_call(PBVault *vault,const char *operation,const char *request,PBBuffer *result,PBBuffer *error);
// 专用本地连接执行双向同步。0 只读检查，1 连接已有库，2 初始化，3 用本机授权续传。
// 返回 0 表示失败，检查时 2 表示已有库，否则 2 表示本地列表改变。仅首次绑定输出远端密钥。
typedef int (*PBCancelled)(void);
int pb_sync(PBVault *vault,int mode,const char *url,const char *user,const char *access,const char *credential,
            PBCancelled cancelled,PBBuffer *key,PBBuffer *error);
// 补存时必须重新验证主密码。新建或验证成功后只可领取一次，用 pb_release 清除结果。
int pb_verify_recovery_password(PBVault *vault,const char *password,PBBuffer *error);
PBBuffer pb_take_recovery_key(PBVault *vault);
void pb_release(PBBuffer buffer);
void pb_close(PBVault *vault);
#ifdef __cplusplus
}
#endif
