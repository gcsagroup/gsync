#pragma once
// 直连协议的传输边界。只接受清单和内容哈希对象，缓存由解锁会话持有。
#include "vault_store.hpp"

namespace pb {
struct ObjectResponse { unsigned long code{}; Bytes data; std::string etag; };

class VaultTransport {
public:
    virtual ~VaultTransport() = default;
    // 返回 HTTP 状态供事务层区分对象缺失、条件冲突和认证失败。
    virtual ObjectResponse fetch(std::string_view name, std::string_view previousTag = {}) = 0;
    // 原标签为空表示仅创建，否则以该强标签为条件原子替换。
    virtual ObjectResponse publish(std::string_view name, const Bytes& body, std::string_view previousTag = {}) = 0;
};
std::shared_ptr<VaultTransport> vaultWebDAV(std::wstring_view address, std::wstring_view user, std::wstring_view password);
}
