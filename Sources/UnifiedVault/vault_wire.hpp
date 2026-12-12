#pragma once
// docs/format/vault-value.proto 的有界编码接口。仅处理内存缓冲区，无网络或文件副作用。
#include "vault_store.hpp"
namespace pb::wire {
Bytes encode(const Json& value);
Json decode(std::span<const unsigned char> bytes);
}
