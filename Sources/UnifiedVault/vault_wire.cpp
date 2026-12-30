// 远端值协议。每个 Value 必须只有一个类型；拒绝超长、过深、重复键和溢出的输入。
#include "vault_wire.hpp"
#include <bit>

namespace pb::wire {
namespace {
constexpr size_t maxBytes = 2 * 1024 * 1024;
constexpr unsigned maxValues = 100000;
void check(bool valid) { if (!valid) throw Fault("远端保险库二进制结构无效或超过大小限制。"); }
void varint(Bytes& out, uint64_t value) {
    while (value >= 128) { out.push_back(static_cast<unsigned char>(value | 128)); value >>= 7; }
    out.push_back(static_cast<unsigned char>(value));
}
void field(Bytes& out, unsigned tag, std::span<const unsigned char> data) {
    size_t header = 2; // 单字节字段编号及至少一字节的长度。
    for (auto n=data.size(); n>=128; n>>=7) ++header;
    check(data.size() <= maxBytes-header && out.size() <= maxBytes-header-data.size());
    out.push_back(static_cast<unsigned char>(tag));
    varint(out, data.size());
    out.insert(out.end(), data.begin(), data.end());
}
// Protobuf 的文本与键必须和 Java 的严格 UTF-8 解码一致。排除过长编码、代理项及超出
// Unicode 范围的标量，不改写原始字节。二进制字段不走文本检查。
void checkText(std::span<const unsigned char> data) {
    for (size_t i=0; i<data.size();) {
        const auto lead=data[i++];
        if (lead<0x80) continue;
        check(lead>=0xc2 && lead<=0xf4);
        const unsigned count=lead<0xe0 ? 1 : lead<0xf0 ? 2 : 3;
        check(count<=data.size()-i);
        const auto second=data[i];
        if (lead==0xe0) check(second>=0xa0);
        if (lead==0xed) check(second<0xa0);
        if (lead==0xf0) check(second>=0x90);
        if (lead==0xf4) check(second<0x90);
        for (unsigned j=0; j<count; ++j) check((data[i++]&0xc0)==0x80);
    }
}
void stringField(Bytes& out, unsigned tag, const std::string& s) {
    check(s.size()<=maxBytes);
    std::span<const unsigned char> bytes{reinterpret_cast<const unsigned char*>(s.data()), s.size()};
    checkText(bytes);
    field(out, tag, bytes);
}
Bytes write(const Json& v, unsigned depth, unsigned& budget) {
    check(depth <= 32 && budget);
    --budget;
    Bytes out;
    if (v.is_string()) stringField(out, 10, v.get_ref<const std::string&>());
    else if (v.is_number_unsigned()) { out.push_back(16); varint(out, v.get<uint64_t>()); }
    else if (v.is_number_integer()) {
        const auto number = v.get<int64_t>();
        out.push_back(24);
        varint(out, (static_cast<uint64_t>(number) << 1) ^ static_cast<uint64_t>(-(number < 0)));
    } else if (v.is_boolean()) out = {32, static_cast<unsigned char>(v.get<bool>())};
    else if (v.is_binary()) field(out, 42, v.get_binary());
    else if (v.is_null()) out = {64, 1};
    else {
        check((v.is_array() || v.is_object()) && v.size()<=budget);
        Bytes content;
        if (v.is_array()) {
            // 数组按原顺序写入，避免 items() 为每个下标生成无用的字符串键。
            for (const auto& value : v) field(content, 10, write(value, depth+1, budget));
        } else {
            for (const auto& [key, value] : v.items()) {
                Bytes named;
                stringField(named, 10, key);
                field(named, 18, write(value, depth+1, budget));
                field(content, 10, named);
            }
        }
        field(out, v.is_array() ? 50 : 58, content);
    }
    check(out.size() <= maxBytes);
    return out;
}

struct Reader {
    std::span<const unsigned char> input;
    uint64_t number() {
        uint64_t result{};
        for (unsigned shift=0; shift<64; shift+=7) {
            check(!input.empty());
            unsigned byte = input.front();
            input = input.subspan(1);
            check(shift != 63 || byte <= 1);
            result |= static_cast<uint64_t>(byte & 127) << shift;
            if (byte < 128) return result;
        }
        throw Fault("保险库整数超过上限。");
    }
    Reader bytes() {
        auto length = number();
        check(length <= input.size());
        auto value = input.first(static_cast<size_t>(length));
        input = input.subspan(value.size());
        return {value};
    }
    std::string text() {
        auto data = bytes().input;
        checkText(data);
        return std::string(data.begin(), data.end());
    }
};

Json read(Reader r, unsigned depth, unsigned& budget) {
    check(depth <= 32 && budget);
    --budget;
    Json result;
    const auto tag = r.number();
    switch (tag) {
    case 10: result = r.text(); break;
    case 16: result = r.number(); break;
    case 24: {
        const auto n = r.number();
        result = std::bit_cast<int64_t>((n >> 1) ^ (uint64_t{0} - (n & 1)));
        break;
    }
    case 32: { const auto n = r.number(); check(n <= 1); result = n != 0; break; }
    case 42: { const auto b = r.bytes().input; result = Json::binary(Bytes(b.begin(), b.end())); break; }
    case 64: check(r.number() == 1); break;
    case 50: case 58: {
        auto fields = r.bytes();
        result = tag == 50 ? Json::array() : Json::object();
        while (!fields.input.empty()) {
            check(fields.number() == 10);
            auto child = fields.bytes();
            if (tag == 50) result.push_back(read(child, depth+1, budget));
            else {
                check(child.number() == 10);
                auto key = child.text();
                check(!result.contains(key) && child.number() == 18);
                result[key] = read(child.bytes(), depth+1, budget);
                check(child.input.empty());
            }
        }
        break;
    }
    default: throw Fault("不支持的保险库字段类型。");
    }
    check(r.input.empty());
    return result;
}
}
Bytes encode(const Json& value) {
    unsigned budget = maxValues;
    return write(value, 0, budget);
}
Json decode(std::span<const unsigned char> bytes) {
    check(bytes.size() <= maxBytes);
    unsigned budget = maxValues;
    return read({bytes}, 0, budget);
}
}
