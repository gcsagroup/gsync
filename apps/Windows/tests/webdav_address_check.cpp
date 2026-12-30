// 使用合成网卡测试排序与回退，无需禁用真实网卡或改变系统路由。
#include "../webdav/listen_addresses.hpp"
#include <cassert>

int main() {
    using namespace pb::davhost;
    using enum InterfaceKind;
    // HTTP 的私网边界不能外扩。HTTPS 可列出公网单播，但不能把保留段或回环伪装成网卡。
    assert(eligibleIPv4(10, 0, true) && eligibleIPv4(192, 168, true));
    assert(eligibleIPv4(172, 16, true) && eligibleIPv4(172, 31, true));
    assert(!eligibleIPv4(172, 15, true) && !eligibleIPv4(172, 32, true));
    assert(!eligibleIPv4(192, 169, true) && eligibleIPv4(192, 169, false));
    for (auto first : {0, 127, 224, 239, 240, 255}) assert(!eligibleIPv4(first, 1, false));
    const std::vector<ListenAddress> candidates{
        {other, 1, L"10.8.0.1"}, {wifi, 5, L"192.168.1.12"}, {ethernet, 25, L"192.168.1.11"},
        {ethernet, 10, L"192.168.1.10"}, {other, 2, L"192.168.1.11"}
    };
    assert((orderedAddresses(candidates, true) == std::vector<std::wstring>{
        L"192.168.1.10", L"192.168.1.11", L"192.168.1.12", L"10.8.0.1", L"127.0.0.1"}));
    assert((orderedAddresses({candidates[0], candidates[1]}, true).front() == L"192.168.1.12"));
    assert((orderedAddresses({}, true) == std::vector<std::wstring>{L"127.0.0.1"}));
    assert(orderedAddresses({}, false).empty());
    // 相同优先级保留系统顺序。网卡重复返回回环也只能由调用方决定是否在末尾提供一次。
    const std::vector<ListenAddress> repeated{{ethernet, 1, L"127.0.0.1"}, {wifi, 1, L"10.0.0.2"},
        {wifi, 1, L"10.0.0.1"}, {wifi, 1, L"10.0.0.2"}};
    assert((orderedAddresses(repeated, true) == std::vector<std::wstring>{L"10.0.0.2", L"10.0.0.1", L"127.0.0.1"}));
    assert(orderedAddresses(repeated, false).size() == 2);
}
