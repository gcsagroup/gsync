#pragma once
// 直连会话只依赖对象传输，接口不接受本机文件路径。新建与打开必须由用户分别选择。
#include "vault_transport.hpp"
namespace pb {
std::shared_ptr<RevisionStore> openRemoteVault(std::shared_ptr<VaultTransport> transport, std::string_view password, bool create);
}
