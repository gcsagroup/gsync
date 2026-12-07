// 使用合成网卡测试排序与回退，无需禁用真实网卡或改变系统路由。
#include "../webdav/listen_addresses.hpp"
#include <cassert>

int main() {
    using namespace pb::davhost;
    using enum InterfaceKind;
    const std::vector<ListenAddress> candidates{
        {other, 1, L"10.8.0.1"}, {wifi, 5, L"192.168.1.12"}, {ethernet, 25, L"192.168.1.11"},
        {ethernet, 10, L"192.168.1.10"}, {other, 2, L"192.168.1.11"}
    };
    assert((orderedAddresses(candidates, true) == std::vector<std::wstring>{
        L"192.168.1.10", L"192.168.1.11", L"192.168.1.12", L"10.8.0.1", L"127.0.0.1"}));
    assert((orderedAddresses({candidates[0], candidates[1]}, true).front() == L"192.168.1.12"));
    assert((orderedAddresses({}, true) == std::vector<std::wstring>{L"127.0.0.1"}));
    assert(orderedAddresses({}, false).empty());
}
