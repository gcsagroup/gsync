#pragma once
// 监听地址的排序与网卡枚举分开，断网和多网卡情况下都保留手动选择回环的入口。
#include <algorithm>
#include <string>
#include <tuple>
#include <string_view>
#include <unordered_set>
#include <vector>

namespace pb::davhost {
enum class InterfaceKind { ethernet, wifi, other };
struct ListenAddress {
    InterfaceKind kind;
    unsigned long metric;
    std::wstring ip;
};

// 只接受网卡上的单播地址。回环由界面单独补入，明文局域网模式只能使用三个私网段。
inline bool eligibleIPv4(unsigned char first, unsigned char second, bool privateOnly) {
    if (!first || first == 127 || first >= 224) return false;
    return !privateOnly || first == 10 || (first == 172 && second >= 16 && second <= 31) ||
           (first == 192 && second == 168);
}

// 优先使用有线、其次 Wi-Fi，虚拟等其他接口排在其后。同类接口遵循系统 IPv4 跃点数。
inline std::vector<std::wstring> orderedAddresses(std::vector<ListenAddress> candidates, bool includeLoopback) {
    std::stable_sort(candidates.begin(), candidates.end(), [](const auto& a, const auto& b) {
        return std::tie(a.kind, a.metric) < std::tie(b.kind, b.metric);
    });
    // 排序后首次出现的地址来自优先级最高的接口，无需为每个别名再遍历整个结果。
    std::unordered_set<std::wstring_view> seen;
    std::vector<std::wstring> result;
    // 一次预留全部容量，索引只借用结果字符串，后续插入不得使已有视图失效。
    result.reserve(candidates.size() + includeLoopback);
    for (auto& address : candidates) {
        if (address.ip == L"127.0.0.1" || seen.contains(address.ip)) continue;
        result.push_back(std::move(address.ip));
        seen.emplace(result.back());
    }
    if (includeLoopback) result.emplace_back(L"127.0.0.1");
    return result;
}
}
