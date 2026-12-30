#pragma once
// docs/format/vault-value.proto 的有界编码接口。仅处理内存缓冲区，无网络或文件副作用。
#include "vault_store.hpp"
namespace pb::wire {
// 读写采用同一组限制，含根节点最多十万个值、嵌套 32 层，完整编码最多 2 MiB。
Bytes encode(const Json& value);
// 只接受单个完整值。键和字符串须为有效 UTF-8，二进制字段保留任意字节。
Json decode(std::span<const unsigned char> bytes);
}
