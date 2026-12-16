#pragma once
// Qt 持久解锁专用的系统密钥接口。只操作当前 Windows 账号下 Gsync 自己的 Passport 密钥。
#include <windows.h>
#include "vault.hpp"
#include <functional>

namespace pb::passport {
// 为随机授权标识创建独立密钥，系统确认后只返回 RSA 密文。调用方在发布失败时负责撤销。
Bytes wrap(const std::wstring& id, HWND owner, Bytes vaultKey);
// 只有本次系统验证成功才可短暂使用库密钥。回调结束或抛错都会擦除明文。
void unwrap(const std::wstring& id, HWND owner, const Bytes& sealed,
            const std::function<void(const Bytes&)>& use);
// 删除指定授权的系统私钥。重复撤销已经不存在的密钥视为成功。
void erase(const std::wstring& id);
}
