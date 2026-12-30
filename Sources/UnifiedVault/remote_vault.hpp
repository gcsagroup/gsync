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
// 同一绑定内最后一次成功交换的起始本地代次和已确认远端代次。切换绑定必须重置。
struct SyncProgress {
    int64_t local = -1, remote = -1;
};
// 只有本轮刚从服务端打开的会话才能复用已读清单。常驻会话每轮开始都要重新探测。
enum class SyncManifest { justOpened, refresh };
// 调用方独占同一身份的两个已解锁库，返回本地可见条目是否改变。失败保留上一轮回执。
bool synchronizeVault(SqlVault& local, RevisionStore& remote, SyncProgress& progress, SyncManifest manifest);
}
