#pragma once
// 直连会话只依赖对象传输，接口不接受本机文件路径。新建与打开必须由用户分别选择。
#include "vault_transport.hpp"
namespace pb {
// 打开时在同一在线清单上自动识别凭据；recovery 为真时只尝试原始密钥。创建始终使用主密码。
std::shared_ptr<RevisionStore> openRemoteVault(std::shared_ptr<VaultTransport> transport, std::string_view password, bool create, bool recovery = false);
class SqlVault;
// 恢复仅在目标目录没有保险库时发布清单。所有正文和历史均以目标主密码重新加密。
void restoreRemoteVault(std::shared_ptr<VaultTransport> target,std::string_view password,const SqlVault& source);
}
