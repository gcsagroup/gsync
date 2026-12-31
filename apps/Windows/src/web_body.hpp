#pragma once
// Windows 网页、归档资源及模型响应的有界读取。调用方负责网络超时、取消检查和句柄生命周期。
#include "vault_store.hpp"
#include <algorithm>
#include <array>

namespace pb {
inline constexpr const char* archiveTotalLimit = "网页资源总量达到 32 MB 限制";

// 同页资源串行借用剩余额度，独立的网页和模型请求只设单次上限。
struct WebBodyLimit {
    size_t maximum;
    const char* failure;
    size_t* remaining{};
};

// read 最多写入指定长度，零表示 EOF。先拒绝超长声明；未知长度只多读一个字节来判断是否超限。
template<class Read>
std::string readWebBody(WebBodyLimit budget, std::wstring_view length, Read read) {
    const bool limitedByPage = budget.remaining && *budget.remaining < budget.maximum;
    const size_t limit = limitedByPage ? *budget.remaining : budget.maximum;
    const char* reason = limitedByPage ? archiveTotalLimit : budget.failure;
    size_t expected = 0;
    for (const auto ch : length) {
        if (ch < L'0' || ch > L'9') throw Fault("响应正文长度无效");
        const auto digit = static_cast<size_t>(ch - L'0');
        if (expected > limit / 10 || (expected == limit / 10 && digit > limit % 10)) throw Fault(reason);
        expected = expected * 10 + digit;
    }
    std::array<char, 16384> buffer;
    std::string bytes;
    bytes.reserve(expected);
    for (;;) {
        const auto space = (length.empty() ? limit : expected) - bytes.size();
        const auto requested = space < buffer.size() ? space + 1 : buffer.size();
        const size_t count = read(buffer.data(), requested);
        if (!count) break;
        // 即使本次请求随后失败，实际收到的数据也计入总量，不能通过多次失败绕过上限。
        if (budget.remaining) *budget.remaining -= std::min(*budget.remaining, count);
        if (count > space) throw Fault(!length.empty() && expected < limit ? "响应正文长度不符" : reason);
        bytes.append(buffer.data(), count);
    }
    if (!length.empty() && bytes.size() != expected) throw Fault("响应正文未接收完整");
    return bytes;
}
}
