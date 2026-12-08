#pragma once
// 已认证浏览器的密码访问边界。调用方先取得本次会话的网站授权，凭据操作再次核对精确 HTTPS 来源。
#include "vault.hpp"
namespace pb {
std::string credentialOrigin(std::string_view url);
Json browserCredential(Vault& vault, const Json& request, const std::string& origin);
}
