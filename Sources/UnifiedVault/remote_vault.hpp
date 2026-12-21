#pragma once
// 直连会话只依赖对象传输。新建需要显式提交，并依靠清单的条件写入避免覆盖已有库。
#include "vault_transport.hpp"
namespace pb {
// 目标已有清单或其他设备抢先完成初始化。调用方应转到解锁，不能用新密码替换原库。
struct RemoteVaultExists : Fault { RemoteVaultExists() : Fault("此目录已有保险库，请解锁。") {} };
// 打开时在同一在线清单上自动识别凭据；recovery 为真时只尝试原始密钥。创建始终使用主密码。
std::shared_ptr<RevisionStore> openRemoteVault(std::shared_ptr<VaultTransport> transport, std::string_view password, bool create, bool recovery = false);
class SqlVault;
// 恢复仅在目标目录没有保险库时发布清单。所有正文和历史均以目标主密码重新加密。
std::shared_ptr<RevisionStore> restoreRemoteVault(std::shared_ptr<VaultTransport> target,std::string_view password,const SqlVault& source);
// 分类预览只对指定代次有效，远端条件写冲突时不允许重放到新的目录树。
void commitBookmarkPlan(RevisionStore& store, int64_t generation, std::span<const Json> rows);
// 对同一身份的两个已解锁库交换增量。调用方独占远端会话，返回值表示是否有本地可见条目改变。
bool synchronizeVault(SqlVault& local, RevisionStore& remote);
}
