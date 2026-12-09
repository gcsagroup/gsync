// 远端值协议。每个 Value 必须只有一个类型；拒绝超长、过深、重复键和溢出的输入。
#include "vault_wire.hpp"
#include <bit>

namespace pb::wire {
namespace {
constexpr size_t maxBytes = 2 * 1024 * 1024;
void check(bool valid) { if (!valid) throw Fault("远端保险库二进制结构无效或超过大小限制。"); }
void varint(Bytes& out, uint64_t value) {
    while (value >= 128) { out.push_back(static_cast<unsigned char>(value | 128)); value >>= 7; }
    out.push_back(static_cast<unsigned char>(value));
}
void field(Bytes& out, unsigned tag, std::span<const unsigned char> data) {
    check(data.size() <= maxBytes && out.size() <= maxBytes-data.size());
    out.push_back(static_cast<unsigned char>(tag));
    varint(out, data.size());
    out.insert(out.end(), data.begin(), data.end());
}
void stringField(Bytes& out, unsigned tag, const std::string& s) {
    field(out, tag, {reinterpret_cast<const unsigned char*>(s.data()), s.size()});
}
Bytes write(const Json& v, unsigned depth) {
    check(depth <= 32);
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
        check(v.is_array() || v.is_object());
        Bytes content;
        for (const auto& [key, value] : v.items()) {
            auto child = write(value, depth+1);
            if (v.is_array()) field(content, 10, child);
            else {
                Bytes named;
                stringField(named, 10, key);
                field(named, 18, child);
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
Bytes encode(const Json& value) { return write(value, 0); }
Json decode(std::span<const unsigned char> bytes) {
    check(bytes.size() <= maxBytes);
    unsigned budget = 100000;
    return read({bytes}, 0, budget);
}
}
