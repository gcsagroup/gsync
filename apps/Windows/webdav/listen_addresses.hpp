#pragma once
// 监听地址的排序与网卡枚举分开，断网和多网卡情况下都保留手动选择回环的入口。
#include <algorithm>
#include <string>
#include <tuple>
#include <vector>

namespace pb::davhost {
enum class InterfaceKind { ethernet, wifi, other };
struct ListenAddress {
    InterfaceKind kind;
    unsigned long metric;
    std::wstring ip;
};

// 优先使用有线、其次 Wi-Fi，虚拟等其他接口排在其后。同类接口遵循系统 IPv4 跃点数。
inline std::vector<std::wstring> orderedAddresses(std::vector<ListenAddress> candidates, bool includeLoopback) {
    std::stable_sort(candidates.begin(), candidates.end(), [](const auto& a, const auto& b) {
        return std::tie(a.kind, a.metric) < std::tie(b.kind, b.metric);
    });
    std::vector<std::wstring> result;
    for (auto& address : candidates) {
        if (std::ranges::find(result, address.ip) == result.end()) result.push_back(std::move(address.ip));
    }
    if (includeLoopback) result.emplace_back(L"127.0.0.1");
    return result;
}
}
