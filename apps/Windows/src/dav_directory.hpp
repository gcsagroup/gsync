#pragma once
// 仅解析单次 PROPFIND 的响应，网络请求和同源路径解析由 WebDAV 客户端负责。
#include "vault_store.hpp"
#include <functional>
#include <optional>
#include <set>

namespace pb {
// child 返回空串表示目录自身，空值表示无法识别的地址。创建保险库时仅允许目录自身。
std::set<std::string> parseDavDirectory(const Bytes& data, bool requireEmpty,
    const std::function<std::optional<std::string>(const std::wstring&)>& child);
}
