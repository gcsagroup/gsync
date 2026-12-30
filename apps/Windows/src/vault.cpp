// Windows 保险库负责验证修订、持久化本机状态，并在同步时合并两个设备的编辑。
#include "vault.hpp"
#include "attachment_blocks.hpp"
#include "bookmark_roots.hpp"
#include <windows.h>
#include <bcrypt.h>
#include <wincrypt.h>
#include <objbase.h>
#include <algorithm>
#include <array>
#include <chrono>
#include <fstream>
#include <limits>
#include <map>
#include <numeric>
#include <tuple>

namespace pb {
namespace {
constexpr size_t attachmentLimit = 10 * 1024 * 1024;
using Records = std::map<std::string, Json>;

void require(bool valid, const char* error = "保险库校验失败。") {
    if (!valid) throw Fault(error);
}

template<class T> void wipe(T& value) {
    if (!value.empty()) SecureZeroMemory(value.data(), value.size() * sizeof(typename T::value_type));
}
template<class T> struct Wipe {
    T& value;
    ~Wipe() { wipe(value); }
};

struct Handle {
    HANDLE value;
    explicit Handle(HANDLE handle) : value(handle) {
        require(handle != INVALID_HANDLE_VALUE, "无法访问本机保险库，可能有另一窗口正在写入。");
    }
    ~Handle() { CloseHandle(value); }
};

struct Algorithm {
    BCRYPT_ALG_HANDLE value{};
    explicit Algorithm(LPCWSTR name, ULONG flags = 0) {
        require(BCryptOpenAlgorithmProvider(&value, name, nullptr, flags) >= 0);
    }
    ~Algorithm() { BCryptCloseAlgorithmProvider(value, 0); }
};

struct Key {
    BCRYPT_KEY_HANDLE value{};
    ~Key() { if (value) BCryptDestroyKey(value); }
};

Bytes bytes(std::string_view input) { return Bytes(input.begin(), input.end()); }

Bytes digest(const Bytes& data) {
    Algorithm algorithm(BCRYPT_SHA256_ALGORITHM);
    Bytes result(32);
    require(BCryptHash(algorithm.value, nullptr, 0, const_cast<PUCHAR>(data.data()),
        static_cast<ULONG>(data.size()), result.data(), 32) >= 0);
    return result;
}

std::string hex(const Bytes& data) {
    std::string result;
    result.reserve(data.size() * 2);
    for (unsigned char byte : data) {
        result += "0123456789abcdef"[byte >> 4];
        result += "0123456789abcdef"[byte & 15];
    }
    return result;
}

std::string id(std::string_view value) {
    require(value.size() == 36);
    std::string result(value);
    for (size_t i = 0; i < result.size(); ++i) {
        char& c = result[i];
        if (i == 8 || i == 13 || i == 18 || i == 23) { require(c == '-'); continue; }
        if (c >= 'A' && c <= 'F') c += 'a' - 'A';
        require((c >= 'a' && c <= 'f') || (c >= '0' && c <= '9'));
    }
    return result;
}

std::string newID() {
    GUID guid{};
    require(SUCCEEDED(CoCreateGuid(&guid)));
    wchar_t value[40]{};
    require(StringFromGUID2(guid, value, 40) == 39);
    // COM 使用大写十六进制，存储主键和协议引用统一使用规范的小写 UUID。
    return id(utf8(std::wstring_view(value + 1, 36)));
}

std::string str(const Json& parent, const char* field) { return parent.at(field).get<std::string>(); }
bool optional(const Json& parent, const char* field) { return parent.contains(field) && !parent[field].is_null(); }
std::string parentID(const Json& item) { return optional(item, "parentID") ? id(str(item, "parentID")) : ""; }

int64_t signedNumber(const Json& value) {
    require(value.is_number_integer());
    if (value.is_number_unsigned()) require(value.get<uint64_t>() <= INT64_MAX);
    return value.get<int64_t>();
}

uint64_t nonnegative(const Json& value) {
    require(value.is_number_integer());
    if (!value.is_number_unsigned()) require(value.get<int64_t>() >= 0);
    return value.get<uint64_t>();
}

auto timestamp(const Json& revision) {
    const auto& time = revision.at("time");
    return std::pair(signedNumber(time.at("milliseconds")), nonnegative(time.at("counter")));
}

auto priority(const Json& revision) {
    return std::tuple(timestamp(revision), id(str(revision, "deviceID")), id(str(revision, "id")));
}

Json parse(const Bytes& data) {
    require(data.size() <= maxObject);
    // Swift JSONDecoder 能处理的对象远浅于此限制。限制深度避免恶意备份耗尽栈。
    auto limit = [](int depth, Json::parse_event_t, Json&) {
        require(depth <= 64);
        return true;
    };
    return Json::parse(data, limit);
}

Bytes serialized(const Json& value) {
    std::string encoded = value.dump();
    Wipe clear{encoded};
    require(encoded.size() <= maxObject, "保险库超过大小上限。");
    return bytes(encoded);
}

Bytes binary(const Json& object, const char* field) { return decode64(str(object, field)); }

Bytes derive(std::string_view password, Bytes salt, uint64_t count) {
    require(password.size() <= 4096 && salt.size() == 32 && count >= 600000 && count <= 2000000);
    Algorithm hmac(BCRYPT_SHA256_ALGORITHM, BCRYPT_ALG_HANDLE_HMAC_FLAG);
    Bytes result(32);
    require(BCryptDeriveKeyPBKDF2(hmac.value, reinterpret_cast<PUCHAR>(const_cast<char*>(password.data())),
        static_cast<ULONG>(password.size()), salt.data(), 32, count, result.data(), 32, 0) >= 0);
    return result;
}

Bytes crypt(bool seal, const Bytes& key, Bytes input, std::string_view context) {
    Wipe clear{input};
    require(key.size() == 32 && (seal || input.size() >= 28));
    Algorithm aes(BCRYPT_AES_ALGORITHM);
    require(BCryptSetProperty(aes.value, BCRYPT_CHAINING_MODE,
        reinterpret_cast<PUCHAR>(const_cast<wchar_t*>(BCRYPT_CHAIN_MODE_GCM)), sizeof(BCRYPT_CHAIN_MODE_GCM), 0) >= 0);
    Key secret;
    require(BCryptGenerateSymmetricKey(aes.value, &secret.value, nullptr, 0, const_cast<PUCHAR>(key.data()), 32, 0) >= 0);
    std::array<unsigned char, 12> nonce{};
    std::array<unsigned char, 16> tag{};
    if (seal) require(BCryptGenRandom(nullptr, nonce.data(), 12, BCRYPT_USE_SYSTEM_PREFERRED_RNG) >= 0);
    else {
        std::copy_n(input.begin(), 12, nonce.begin());
        std::copy_n(input.end() - 16, 16, tag.begin());
    }

    BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO info;
    BCRYPT_INIT_AUTH_MODE_INFO(info);
    info.pbNonce = nonce.data();
    info.cbNonce = 12;
    info.pbAuthData = reinterpret_cast<PUCHAR>(const_cast<char*>(context.data()));
    info.cbAuthData = static_cast<ULONG>(context.size());
    info.pbTag = tag.data();
    info.cbTag = 16;
    ULONG written{}, size = static_cast<ULONG>(seal ? input.size() : input.size() - 28);
    Bytes output(seal ? size + 28 : size);
    auto method = seal ? BCryptEncrypt : BCryptDecrypt;
    const auto status = method(secret.value, input.data() + (seal ? 0 : 12), size, &info, nullptr, 0,
        output.data() + (seal ? 12 : 0), size, &written, 0);
    if (status < 0 || written != size) {
        wipe(output);
        if (!seal && static_cast<ULONG>(status) == 0xc000a002UL) // STATUS_AUTH_TAG_MISMATCH
            throw KeyRejected("无法解锁，请核对主密码或恢复密钥。");
        throw Fault("无法验证保险库数据。");
    }
    if (seal) {
        std::copy(nonce.begin(), nonce.end(), output.begin());
        std::copy(tag.begin(), tag.end(), output.end() - 16);
    }
    return output;
}

Json unseal(const Bytes& key, Bytes ciphertext, const std::string& context) {
    auto clear = crypt(false, key, std::move(ciphertext), context);
    Wipe erase{clear};
    return parse(clear);
}

void bounded(const Json& text, size_t limit) {
    require(text.is_string() && text.get_ref<const std::string&>().size() <= limit);
}

void validate(const Json& revision, bool bookmarks) {
    id(str(revision, "id"));
    id(str(revision, "deviceID"));
    require(revision.at("deleted").is_boolean());
    auto [time, counter] = timestamp(revision);
    require(time >= 0 && counter < UINT64_MAX - 1);
    const auto& parents = revision.at("parents");
    require(parents.is_array() && parents.size() <= 10000);

    const auto& item = revision.at("item");
    auto itemID = id(str(item, "id"));
    const auto kind = str(item, "kind");
    const std::set<std::string_view> vaultTypes{"login", "totp", "passkey", "recoveryCodes", "card", "identity", "note"};
    require(itemID != parentID(item));
    require(bookmarks ? kind == "bookmark" || kind == "folder" : vaultTypes.contains(kind));
    signedNumber(item.at("order"));
    bounded(item.at("title"), 8192);
    bounded(item.at("notes"), 1048576);

    const auto& fields = item.at("fields");
    const auto& urls = item.at("urls");
    const auto& attachments = item.at("attachments");
    require(fields.is_object() && fields.size() <= 256 && urls.is_array() && urls.size() <= 100 &&
        attachments.is_array() && attachments.size() <= 100);
    for (const auto& field : fields) bounded(field, 1048576);
    for (const auto& url : urls) bounded(url, 32768);

    std::set<std::string> seen;
    for (const auto& ref : attachments) {
        require(seen.insert(id(str(ref, "id"))).second);
        bounded(ref.at("name"), 1024);
        str(ref, "mediaType");
        auto hash = str(ref, "digest");
        require(hash.size() == 64 && hash.find_first_not_of("0123456789abcdef") == std::string::npos);
        auto data = binary(ref, "data");
        Wipe clear{data};
        if (optional(ref, "remoteSize")) {
            auto length = nonnegative(ref.at("remoteSize"));
            require(data.empty() && length > 0 && length <= attachmentLimit);
        } else require(data.size() <= attachmentLimit && hex(digest(data)) == hash);
    }

    const auto& tags = item.at("tags");
    const auto& source = item.at("sourceData");
    require(tags.is_array() && source.is_object());
    for (const auto& tag : tags) require(tag.is_string());
    for (const auto& field : source) require(field.is_string());
}

bool equivalent(const Json& current, Json incoming) {
    if (current == incoming) return true;
    const auto& a = current.at("item").at("attachments");
    auto& b = incoming.at("item").at("attachments");
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i) {
        bool remoteA = optional(a[i], "remoteSize"), remoteB = optional(b[i], "remoteSize");
        if (remoteA == remoteB) continue;
        const auto lengthA = remoteA ? nonnegative(a[i].at("remoteSize")) : binary(a[i], "data").size();
        const auto lengthB = remoteB ? nonnegative(b[i].at("remoteSize")) : binary(b[i], "data").size();
        if (lengthA != lengthB) return false;
        if (remoteA) b[i]["remoteSize"] = lengthA;
        else b[i].erase("remoteSize");
        b[i]["data"] = a[i]["data"];
    }
    return current == incoming;
}

void add(Records& records, const Json& value) {
    auto [found, inserted] = records.try_emplace(id(str(value, "id")), value);
    require(inserted || equivalent(found->second, value));
}

Records records(const Json& state) {
    Records result;
    for (const auto& revision : state.at("revisions")) add(result, revision);
    return result;
}

void chain(const Records& revisions, bool bookmarks) {
    for (const auto& [_, revision] : revisions) {
        validate(revision, bookmarks);
        const auto itemID = id(str(revision.at("item"), "id"));
        std::set<std::string> seen;
        for (const auto& raw : revision.at("parents")) {
            auto parent = id(raw.get<std::string>());
            auto found = revisions.find(parent);
            require(found != revisions.end() && seen.insert(parent).second &&
                id(str(found->second.at("item"), "id")) == itemID && timestamp(found->second) < timestamp(revision));
        }
    }
}

using Current = std::map<std::string, const Json*>;
Current latest(const Json& state) {
    Current result;
    for (const auto& revision : state.at("revisions")) {
        auto& winner = result[id(str(revision.at("item"), "id"))];
        if (!winner || priority(*winner) < priority(revision)) winner = &revision;
    }
    return result;
}

// 各设备从同一旧版本独立升级时生成同一修订。只前进该条目的逻辑时钟，
// 避免今天打开一份旧备份时，用今天的时间戳覆盖其他设备上更新的手动移动。
Json treeRevision(const Json& item, const Json* prior, const std::string& spaceID) {
    const std::string previous = prior ? id(str(*prior, "id")) : "";
    auto hash = digest(bytes("PBsync|bookmark-roots-v1|" + spaceID + "|" + id(str(item, "id")) + "|" + previous));
    hash[6] = (hash[6] & 0x0f) | 0x80;
    hash[8] = (hash[8] & 0x3f) | 0x80;
    auto key = hex(hash);
    auto revisionID = key.substr(0,8) + "-" + key.substr(8,4) + "-" + key.substr(12,4) + "-" +
        key.substr(16,4) + "-" + key.substr(20,12);
    auto when = prior ? timestamp(*prior) : std::pair<int64_t, uint64_t>{0, 0};
    if (prior) {
        if (when.second < UINT64_MAX - 2) ++when.second;
        else { require(when.first < INT64_MAX); ++when.first; when.second = 0; }
    }
    return {{"id", revisionID}, {"deviceID", "00000000-0000-0000-0000-000000000000"},
        {"time", {{"milliseconds", when.first}, {"counter", when.second}}},
        {"parents", prior ? Json::array({prior->at("id")}) : Json::array()}, {"item", item}, {"deleted", false}};
}

// 仅迁移没有父目录的存量条目。保留显式归类、子树、墓碑和历史，使旧端仍能增量合并。
bool normalizeBookmarkTree(Json& state, const std::string& spaceID) {
    if (state.at("kind") != "bookmarks") return false;
    const auto current = latest(state);
    std::vector<Json> changes;
    for (const auto& root : bookmarkRoots) {
        const auto found = current.find(root.id);
        const Json* prior = found == current.end() ? nullptr : found->second;
        if (!root.required && (!prior || prior->at("deleted") == true)) continue;
        auto item = prior ? prior->at("item") : Json{{"id", root.id}, {"kind","folder"}, {"notes",""},
            {"fields", Json::object()}, {"urls", Json::array()}, {"tags", Json::array()},
            {"attachments", Json::array()}, {"sourceData", Json::object()}};
        require(item.at("kind") == "folder", "内置收藏夹身份与条目类型冲突。");
        item.erase("parentID");
        item["fields"]["browserRoot"] = root.role;
        item["title"] = root.title;
        item["order"] = root.order;
        if (!prior || prior->at("deleted") == true || prior->at("item") != item)
            changes.push_back(treeRevision(item, prior, spaceID));
    }
    for (const auto& [identity, prior] : current) {
        if (prior->at("deleted") == true || bookmarkRoot(identity) || !parentID(prior->at("item")).empty()) continue;
        auto item = prior->at("item");
        item["parentID"] = bookmarkToolbar;
        changes.push_back(treeRevision(item, prior, spaceID));
    }
    for (auto& change : changes) state["revisions"].push_back(std::move(change));
    return !changes.empty();
}

std::string visibleParent(const Json& item, const Current& current) {
    const auto parent = parentID(item);
    std::set<std::string> seen{id(str(item, "id"))};
    for (auto cursor = parent; !cursor.empty();) {
        auto found = current.find(cursor);
        if (found == current.end() || !seen.insert(cursor).second || found->second->at("deleted") == true ||
            found->second->at("item").at("kind") != "folder") return {};
        cursor = parentID(found->second->at("item"));
    }
    return parent;
}

// 单独恢复的收藏可能仍引用回收站中的父目录。界面与扩展应显示在同一个可访问的位置。
std::string displayParent(const Json& item, const Current& current, const std::string& identity) {
    auto parent = visibleParent(item, current);
    if (parent.empty() && (item.at("kind") == "bookmark" || item.at("kind") == "folder") && !bookmarkRoot(identity))
        return bookmarkToolbar;
    return parent;
}

bool hasOriginalEvidence(const Json& analysis) {
    auto hasText = [](const Json& value) {
        return value.is_string() && value.get_ref<const std::string&>().find_first_not_of(" \t\r\n") != std::string::npos;
    };
    auto hasQuotes = [&](const Json& value) {
        return value.is_array() && !value.empty() && std::ranges::all_of(value, hasText);
    };
    return analysis.contains("evidenceVersion") && analysis.at("evidenceVersion").is_number_integer() &&
           analysis.at("evidenceVersion") == 2 && analysis.contains("summary") && hasText(analysis.at("summary")) &&
           analysis.contains("summaryQuotes") && hasQuotes(analysis.at("summaryQuotes")) &&
           analysis.contains("points") && analysis.at("points").is_array() &&
           std::ranges::all_of(analysis.at("points"), hasText) && analysis.contains("pointQuotes") &&
           analysis.at("pointQuotes").is_array() && analysis.at("points").size() == analysis.at("pointQuotes").size() &&
           std::ranges::all_of(analysis.at("pointQuotes"), hasQuotes);
}

Entry entry(const Json& revision, const Current& current, bool secret, bool includeAnalysis = false) {
    const auto& item = revision.at("item");
    const auto& urls = item.at("urls");
    const auto& fields = item.at("fields");
    const auto identity = id(str(item, "id"));
    Entry result{identity, str(item, "kind"), str(item, "title"), displayParent(item, current, identity),
        urls.empty() ? "" : urls.front().get<std::string>(), fields.value("username", ""),
        secret ? str(item, "notes") : "", secret ? fields.value("password", "") : "",
        signedNumber(item.at("order")), revision.at("deleted").get<bool>()};
    result.revision = id(str(revision, "id"));
    result.urls = urls.get<std::vector<std::string>>();
    if ((secret || includeAnalysis) && result.kind == "bookmark" && fields.contains("bookmarkAI") &&
        fields.at("bookmarkAI").is_string()) {
        auto parsed = Json::parse(fields.at("bookmarkAI").get<std::string>(), nullptr, false);
        if (parsed.contains("urls") && parsed.at("urls") == urls && parsed.contains("status") &&
            parsed.at("status").is_string()) {
            if (parsed.at("status") == "complete" && !hasOriginalEvidence(parsed))
                result.analysis = {{"status", "pending"}, {"urls", urls}, {"reason", "请重新阅读全文，生成带原文依据的归纳。"}};
            else
                result.analysis = std::move(parsed);
        }
    }
    return result;
}

}

bool reusableBookmarkAnalysis(const Entry& item) {
    const auto& data = item.analysis;
    return item.kind == "bookmark" && !item.urls.empty() && data.contains("status") && data.at("status") == "complete" &&
           data.contains("urls") && data.at("urls") == item.urls && hasOriginalEvidence(data);
}

void writeAtomic(const Path& file, const Bytes& data) {
    auto temp = file;
    temp += L"." + wide(newID()) + L".tmp";
    try {
        {
            Handle handle(CreateFileW(temp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr));
            DWORD written{};
            require(WriteFile(handle.value, data.data(), static_cast<DWORD>(data.size()), &written, nullptr) &&
                written == data.size() && FlushFileBuffers(handle.value), "本机文件写入失败。");
        }
        require(MoveFileExW(temp.c_str(), file.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH),
            "本机文件替换失败，原文件已保留。");
    } catch (...) {
        DeleteFileW(temp.c_str());
        throw;
    }
}

namespace {
Handle lock(const Path& path) {
    auto name = path;
    name += L".lock";
    return Handle(CreateFileW(name.c_str(), GENERIC_WRITE, 0, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr));
}

std::string device(const Path& root) {
    std::filesystem::create_directories(root);
    auto path = root / L"device-id";
    auto guard = lock(path);
    if (!std::filesystem::exists(path)) writeAtomic(path, bytes(newID()));
    auto data = readFile(path);
    return id(std::string(data.begin(), data.end()));
}

const Json* currentRevision(const Current& items, std::string_view identity) {
    const auto found = items.find(std::string(identity));
    require(found != items.end(), "该条目已变化，请重新选择。");
    return found->second;
}
}

std::wstring wide(std::string_view value) {
    if (value.empty()) return {};
    int size = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, value.data(), static_cast<int>(value.size()), nullptr, 0);
    require(size > 0);
    std::wstring result(size, L'\0');
    require(MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, value.data(), static_cast<int>(value.size()), result.data(), size) == size);
    return result;
}

std::string utf8(std::wstring_view value) {
    if (value.empty()) return {};
    int size = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, value.data(), static_cast<int>(value.size()), nullptr, 0, nullptr, nullptr);
    require(size > 0);
    std::string result(size, '\0');
    require(WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, value.data(), static_cast<int>(value.size()), result.data(),
        size, nullptr, nullptr) == size);
    return result;
}

std::string base64(const Bytes& value) {
    if (value.empty()) return {};
    DWORD size{};
    constexpr DWORD flags = CRYPT_STRING_BASE64 | CRYPT_STRING_NOCRLF;
    require(CryptBinaryToStringA(value.data(), static_cast<DWORD>(value.size()), flags, nullptr, &size));
    std::string result(size, '\0');
    require(CryptBinaryToStringA(value.data(), static_cast<DWORD>(value.size()), flags, result.data(), &size));
    result.resize(size);
    return result;
}

Bytes decode64(std::string_view value) {
    if (value.empty()) return {};
    DWORD size{};
    constexpr DWORD flags = CRYPT_STRING_BASE64 | CRYPT_STRING_STRICT;
    require(CryptStringToBinaryA(value.data(), static_cast<DWORD>(value.size()), flags, nullptr, &size, nullptr, nullptr));
    Bytes result(size);
    require(CryptStringToBinaryA(value.data(), static_cast<DWORD>(value.size()), flags, result.data(), &size, nullptr, nullptr));
    result.resize(size);
    return result;
}

Bytes readFile(const Path& path) {
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    require(bool(in), "无法打开本机保险库。");
    auto size = in.tellg();
    require(size >= 0 && size <= static_cast<std::streamoff>(maxObject), "保险库超过大小上限。");
    Bytes result(static_cast<size_t>(size));
    in.seekg(0);
    require(bool(in.read(reinterpret_cast<char*>(result.data()), size)), "读取本机保险库失败。");
    return result;
}

Bytes sha256(const Bytes& data) { return digest(data); }

Bytes encryptAuthenticated(const Bytes& key, Bytes clear, std::string_view context) {
    return crypt(true, key, std::move(clear), context);
}
Bytes remotePasswordKey(std::string_view password, const Bytes& salt) {
    require(!password.empty(), "请输入保险库主密码。");
    return derive(password, salt, 600000);
}

Bytes decryptAuthenticated(const Bytes& key, Bytes sealed, std::string_view context) {
    return crypt(false, key, std::move(sealed), context);
}

bool objectName(std::string_view value) {
    if (value == "space.gsync") return true;
    if (value.size() != 41 && value.size() != 42) return false;
    if (!value.ends_with(".pbop") && !value.ends_with(".pbatt")) return false;
    try { return id(value.substr(0, 36)) == value.substr(0, 36); }
    catch (const Fault&) { return false; }
}

Vault::Vault(Path file, const Bytes& data, bool local, std::string_view secret, bool recovery, bool bookmarks,
             const Bytes* localKey)
    : file_(std::move(file)) {
    auto archive = parse(data);
    header_ = archive.at("header");
    auto epoch = nonnegative(header_.at("keyEpoch"));
    auto count = nonnegative(header_.at("iterations"));
    auto salt = binary(header_, "salt");
    auto passwordSlot = binary(header_, "passwordSlot");
    auto recoverySlot = binary(header_, "recoverySlot");
    require(header_.at("format").is_number_integer() && header_["format"] == 1 && epoch > 0 &&
        epoch <= INT64_MAX && count >= 600000 && count <= 2000000 && salt.size() == 32 &&
        passwordSlot.size() == 60 && recoverySlot.size() == 60, "不支持此 Gsync 备份格式。");
    context_ = "PBsync|1|" + id(str(header_, "spaceID")) + "|" + std::to_string(epoch) + "|";
    if (localKey) {
        require(localKey->size() == 32, "本机解锁密钥无效。");
        key_ = *localKey;
    } else {
        if (recovery) {
            auto first = secret.find_first_not_of(" \r\n\t");
            require(first != std::string_view::npos, "恢复密钥无效。");
            secret = secret.substr(first, secret.find_last_not_of(" \r\n\t") - first + 1);
        }
        auto wrapping = recovery ? decode64(secret) : derive(secret, salt, count);
        Wipe clear{wrapping};
        require(wrapping.size() == 32, "恢复密钥无效。");
        key_ = crypt(false, wrapping, recovery ? std::move(recoverySlot) : std::move(passwordSlot),
            context_ + (recovery ? "recovery" : "password"));
    }
    try {
        state_ = state(data);
        require(state_["kind"] == (bookmarks ? "bookmarks" : "vault"), "请选择与此备份匹配的数据空间。");
        device_ = device(file_.parent_path());
        if (local) {
            localDigest_ = digest(data);
            if (normalizeBookmarkTree(state_, id(str(header_, "spaceID"))) && state_.at("retired") == false)
                persist(state_);
        }
    } catch (...) { wipe(key_); throw; }
}

Vault::~Vault() { wipe(key_); }

Vault::Vault(std::shared_ptr<RevisionStore> store, const Path& profile, bool bookmarks)
    : profile_(profile), store_(std::move(store)),
      state_({{"kind", bookmarks ? "bookmarks" : "vault"}, {"name", store_->name()},
              {"retired", false}, {"revisions", Json::array()}}),
      context_("PBsync|2|" + store_->identity() + "|"), device_(device(profile)), key_(store_->recoveryKey()) {}

std::shared_ptr<Vault> Vault::view(std::shared_ptr<RevisionStore> store, const Path& profile, bool bookmarks) {
    return std::shared_ptr<Vault>(new Vault(std::move(store), profile, bookmarks));
}

std::vector<Entry> Vault::directory(std::string_view parent, const PageAfter& after, size_t limit) const {
    if (!store_) throw Fault("请选择统一保险库。");
    return store_->directory(parent, after, limit);
}
std::vector<Entry> Vault::folders() const {
    if (!store_) throw Fault("请选择统一保险库。");
    return store_->folders();
}

Json Vault::snapshot() const {
    Json result = state_;
    if (store_) result["revisions"] = store_->current(state_.at("kind") == "bookmarks");
    return result;
}

void Vault::commitChanges(Json next, size_t original, int64_t generation) {
    if (!store_) { persist(std::move(next)); return; }
    auto& rows = next.at("revisions").get_ref<const Json::array_t&>();
    store_->commit(state_.at("kind") == "bookmarks", generation, std::span(rows).subspan(original));
}

// 为单条编辑加载目标及它所引用的目录链，避免解密其他账号或浏览整库历史。
static void addAncestors(Json& state, const RevisionStore& store, std::string parent) {
    std::set<std::string> seen;
    while (!parent.empty() && seen.insert(parent).second) {
        auto row = store.revision(true, parent);
        parent = parentID(row.at("item"));
        state.at("revisions").push_back(std::move(row));
    }
}

std::shared_ptr<Vault> Vault::open(const Path& file, std::string_view secret, bool recovery, bool bookmarks) {
    return std::shared_ptr<Vault>(new Vault(file, readFile(file), true, secret, recovery, bookmarks));
}
std::shared_ptr<Vault> Vault::openWithDeviceKey(const Path& file, const Bytes& key, bool bookmarks) {
    return std::shared_ptr<Vault>(new Vault(file, readFile(file), true, {}, false, bookmarks, &key));
}
Bytes Vault::deviceUnlockKey() const { return key_; }
std::shared_ptr<Vault> Vault::restore(const Path& file, const Bytes& data, std::string_view secret, bool recovery, bool bookmarks) {
    auto vault = std::shared_ptr<Vault>(new Vault(file, data, false, secret, recovery, bookmarks));
    normalizeBookmarkTree(vault->state_, id(str(vault->header_, "spaceID")));
    vault->persist(vault->state_);
    return vault;
}
std::shared_ptr<Vault> Vault::connect(const Path& file, Storage& storage, std::string_view secret, bool bookmarks) {
    auto vault = std::shared_ptr<Vault>(new Vault(file, storage.read("space.gsync"), false, secret, false, bookmarks));
    SyncResult committed{};
    vault->exchange(storage, false, committed);
    return vault;
}

Json Vault::state(const Bytes& data) const {
    auto archive = parse(data);
    require(archive.at("header") == header_, "远端密钥保护或空间身份已变更，请重新连接。");
    auto state = unseal(key_, binary(archive, "sealedState"), context_ + "state");
    auto kind = str(state, "kind");
    str(state, "name");
    require((kind == "bookmarks" || kind == "vault") && nonnegative(state.at("generation")) > 0 &&
        state.at("retired").is_boolean() && state.at("revisions").is_array());
    chain(records(state), kind == "bookmarks");
    return state;
}

Json Vault::operation(const Bytes& data, std::string_view name, bool bookmarks) const {
    auto object = parse(data);
    auto revisionID = id(str(object, "id"));
    require(revisionID + ".pbop" == name && id(str(object, "spaceID")) == id(str(header_, "spaceID")) &&
        object.at("keyEpoch") == header_.at("keyEpoch"));
    auto revision = unseal(key_, binary(object, "sealed"), context_ + "operation:" + revisionID);
    require(id(str(revision, "id")) == revisionID);
    validate(revision, bookmarks);
    return revision;
}

void Vault::persist(Json next) {
    const auto encrypted = crypt(true, key_, serialized(next), context_ + "state");
    const auto data = serialized(Json{{"header", header_}, {"sealedState", base64(encrypted)}});
    auto guard = lock(file_);
    require(std::filesystem::exists(file_) == localDigest_.has_value() &&
        (!localDigest_ || digest(readFile(file_)) == *localDigest_), "本机保险库已变化，请重新打开。");
    writeAtomic(file_, data);
    localDigest_ = digest(data);
    state_ = std::move(next);
}

std::string Vault::name() const {
    std::lock_guard guard(stateMutex_);
    return str(state_, "name");
}

static std::vector<Entry> sortedEntries(const Current& current, bool trash, bool includeAnalysis = false) {
    std::vector<Entry> output;
    for (const auto& [_, value] : current) {
        if (value->at("deleted") == trash) output.push_back(entry(*value, current, false, includeAnalysis));
    }
    std::sort(output.begin(), output.end(), [](const Entry& a, const Entry& b) {
        return std::tie(a.order, a.id) < std::tie(b.order, b.id);
    });
    return output;
}

std::vector<Entry> Vault::entries(bool trash) const {
    std::lock_guard guard(stateMutex_);
    if (store_) return store_->summaries(state_.at("kind") == "bookmarks", trash);
    return sortedEntries(latest(state_), trash);
}

std::vector<BookmarkURL> Vault::bookmarkURLs(std::vector<Entry>* entries) const {
    std::lock_guard guard(stateMutex_);
    const auto view = snapshot();
    // AI 选择和读取共享同一份修订快照。普通网页导出不解析摘要，也不需要解出备注。
    auto rows = sortedEntries(latest(view), false, entries != nullptr);
    std::vector<BookmarkURL> result;
    for (const auto& row : rows) {
        if (row.kind == "bookmark") {
            for (const auto& address : row.urls)
                result.push_back({row.title, address, row.id});
        }
    }
    if (entries) *entries = std::move(rows);
    std::stable_sort(result.begin(), result.end(), [](const auto& a, const auto& b) {
        return std::tie(a.title, a.url) < std::tie(b.title, b.url);
    });
    return result;
}

Entry Vault::detail(std::string_view identity, std::vector<AttachmentInfo>* files) const {
    std::lock_guard guard(stateMutex_);
    auto fromRevision = [&](const Json& row, const Current& current) {
        if (files) {
            files->clear();
            for (const auto& part : row.at("item").at("attachments"))
                files->push_back({str(part, "id"), str(part, "name")});
        }
        return entry(row, current, true);
    };
    if (store_) {
        const bool bookmarks = state_.at("kind") == "bookmarks";
        auto row = store_->revision(bookmarks, identity);
        Json view{{"revisions", Json::array()}};
        if (bookmarks) addAncestors(view, *store_, parentID(row.at("item")));
        return fromRevision(row, latest(view));
    }
    const auto current = latest(state_);
    return fromRevision(*currentRevision(current, identity), current);
}

bool Vault::confirmed(const UnconfirmedCommit& pending) const {
    std::lock_guard guard(stateMutex_);
    return store_ && store_->confirmed(pending);
}

void Vault::writable() const { require(state_["retired"] == false, "此同步位置已冻结。"); }

std::string Vault::append(Json& target, const Json& item, const Json* parent, bool deleted) {
    std::pair<int64_t, uint64_t> last=parent?timestamp(*parent):std::pair<int64_t,uint64_t>{};
    for (const auto& row : target["revisions"]) last = std::max(last, timestamp(row));
    const auto now = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
    if (now > last.first) last = {now, 0};
    else ++last.second;
    Json ancestry = Json::array();
    if (parent) ancestry.push_back(parent->at("id"));
    auto revisionID = newID();
    Json revision{{"id", revisionID}, {"deviceID", device_}, {"time", {{"milliseconds", last.first}, {"counter", last.second}}},
        {"parents", ancestry}, {"item", item}, {"deleted", deleted}};
    validate(revision, target["kind"] == "bookmarks");
    target["revisions"].push_back(revision);
    return revisionID;
}

// 对元数据副本逐项应用修改。不可变块可复用，只有提交新修订才会改变可见的附件列表。
static void putAttachment(RevisionStore& store, Json& parts, std::string_view id, const std::string& name, const Bytes& data) {
    auto part = std::find_if(parts.begin(), parts.end(), [&](const Json& file) { return file.at("id") == id; });
    if (id.empty()) {
        require(parts.size() < 100, "附件数量已达上限。");
        parts.push_back(attachmentBlocks::create(store, newID(), name, data, {}));
    } else {
        require(part != parts.end(), "附件不存在。");
        *part = attachmentBlocks::create(store, std::string(id), name, data, *part);
    }
}

static void applyAttachmentChanges(RevisionStore& store, Json& parts, std::span<const AttachmentChange> files) {
    for (const auto& file : files) {
        if (file.source.empty()) {
            auto part = std::find_if(parts.begin(), parts.end(), [&](const Json& p) { return p.at("id") == file.id; });
            require(!file.id.empty() && part != parts.end(), "附件不存在。");
            parts.erase(part);
            continue;
        }
        // 在同一个句柄上检查大小并读取，路径指向的文件可能在选择后被替换。
        std::ifstream in(file.source, std::ios::binary | std::ios::ate);
        require(bool(in), "无法打开所选附件。");
        const auto size = in.tellg();
        require(size >= 0 && size <= static_cast<std::streamoff>(attachmentBlocks::maximum), "单个附件不能超过 10 MiB。");
        Bytes data(static_cast<size_t>(size));
        Wipe clear{data};
        in.seekg(0);
        require(bool(in.read(reinterpret_cast<char*>(data.data()), size)), "读取所选附件失败。");
        putAttachment(store, parts, file.id, utf8(file.source.filename().wstring()), data);
    }
}

std::string Vault::save(const Entry& draft, std::span<const AttachmentChange> files) {
    std::lock_guard guard(stateMutex_);
    writable();
    require(draft.title.find_first_not_of(" \r\n\t") != std::string::npos, "请输入条目标题。");
    const bool bookmarks = state_.at("kind") == "bookmarks";
    const auto generation = store_ ? store_->generation() : 0;
    auto base = state_;
    if (store_) {
        if (!draft.id.empty()) base.at("revisions").push_back(store_->revision(bookmarks, draft.id));
        if (bookmarks) addAncestors(base, *store_, draft.parent.empty() ? bookmarkToolbar : draft.parent);
    }
    auto next = base;
    auto current = latest(base);
    const Json* previous = draft.id.empty() ? nullptr : currentRevision(current, draft.id);
    Json item;
    if (previous) {
        require(draft.revision.empty() || draft.revision == str(*previous,"id"), "条目在编辑期间已变化，请核对最新内容。");
        require(previous->at("deleted") == false, "条目已在回收站，请先恢复。");
        item = previous->at("item");
    } else {
        int64_t order = store_ ? store_->maxOrder(bookmarks) : 0;
        if (!store_) for (const auto& [_, value] : current) order = std::max(order, signedNumber(value->at("item").at("order")));
        require(order < INT64_MAX);
        item = {{"id", newID()}, {"kind", draft.kind}, {"order", order + 1}, {"urls", Json::array()},
            {"fields", Json::object()}, {"tags", Json::array()}, {"attachments", Json::array()}, {"sourceData", Json::object()}};
    }
    const auto kind = str(item, "kind");
    require(kind == "bookmark" || kind == "folder" || kind == "login", "此条目仅支持查看。");
    item["title"] = draft.title;
    item["notes"] = draft.notes;
    if (kind != "folder" && (!draft.url.empty() || !item["urls"].empty())) item["urls"][0] = draft.url;
    if (kind == "login") {
        item["fields"]["username"] = draft.username;
        item["fields"]["password"] = draft.password;
    }
    if (state_["kind"] == "bookmarks") {
        require(!bookmarkRoot(id(str(item, "id"))), "内置收藏夹不能编辑。");
        item["parentID"] = draft.parent.empty() ? bookmarkToolbar : id(draft.parent);
        require(!visibleParent(item, current).empty(), "目标目录无效。");
    }
    if (!files.empty()) {
        require(store_ && !bookmarks, "请选择统一密码库。");
        applyAttachmentChanges(*store_, item.at("attachments"), files);
    }
    append(next, item, previous, false);
    commitChanges(std::move(next), base.at("revisions").size(), generation);
    return id(str(item, "id"));
}

// 一次提交本批摘要或已确认的移动，快照已更新时整批停止，便于重新预览。
void Vault::applyAI(std::vector<AIChange>& changes) {
    std::lock_guard guard(stateMutex_);
    writable();
    require(state_.at("kind") == "bookmarks");
    if (changes.empty()) return;
    const auto generation = store_ ? store_->generation() : 0;
    auto base = snapshot();
    const auto current = latest(base);
    const auto original = base.at("revisions").size();
    auto next = base;
    std::map<std::string, std::string> toolbarFolders;
    std::set<std::string> seen;
    int64_t order = 0;
    for (auto& [identity, revision] : current) {
        if (revision->at("deleted") == true) continue;
        const auto& item = revision->at("item");
        order = std::max(order, signedNumber(item.at("order")));
        if (item.at("kind") == "folder" && parentID(item) == bookmarkToolbar)
            toolbarFolders.try_emplace(str(item, "title"), identity);
    }
    auto nextOrder = [&] {
        require(order < INT64_MAX);
        return ++order;
    };
    std::vector<std::string> revisions;
    for (const auto& change : changes) {
        const auto* previous = currentRevision(current, change.id);
        auto item = previous->at("item");
        require(seen.insert(change.id).second && previous->at("deleted") == false &&
                    id(str(*previous, "id")) == change.revision && item.at("kind") == "bookmark",
                "收藏已变化，请重新整理。");
        require(change.analysis.is_object() && change.analysis.at("urls") == item.at("urls"), "收藏网址已变化。");
        const auto status = str(change.analysis, "status");
        require(status == "pending" || (status == "complete" && hasOriginalEvidence(change.analysis)),
                "摘要缺少原文依据，请重新读取全文。");
        item["fields"]["bookmarkAI"] = change.analysis.dump();
        if (change.move) {
            require(status == "complete", "待补读收藏不能分类。");
            auto destination = change.folderID;
            if (!change.newFolder.empty()) {
                require(destination.empty() && change.newFolder.size() <= 512 &&
                        change.newFolder.find_first_not_of(" \t\r\n") != std::string::npos);
                auto [it, inserted] = toolbarFolders.try_emplace(change.newFolder);
                if (inserted) {
                    it->second = newID();
                    Json folder{{"id", it->second},
                                {"kind", "folder"},
                                {"parentID", bookmarkToolbar},
                                {"title", change.newFolder},
                                {"order", nextOrder()},
                                {"notes", ""},
                                {"urls", Json::array()},
                                {"fields", Json::object()},
                                {"tags", Json::array()},
                                {"attachments", Json::array()},
                                {"sourceData", Json::object()}};
                    append(next, folder, nullptr, false);
                }
                destination = it->second;
            } else if (!destination.empty()) {
                const auto* target = currentRevision(current, destination);
                require(target->at("deleted") == false && target->at("item").at("kind") == "folder" &&
                            id(str(*target, "id")) == change.folderRevision,
                        "目标目录已变化，请重新预览。");
            } else {
                destination = bookmarkToolbar;
            }
            if (destination != parentID(item)) {
                item["parentID"] = destination;
                item["order"] = nextOrder();
            }
        }
        revisions.push_back(item == previous->at("item") ? change.revision : id(append(next, item, previous, false)));
    }
    if (next.at("revisions").size() != original) commitChanges(std::move(next), original, generation);
    for (size_t i = 0; i < changes.size(); ++i) changes[i].revision = revisions[i];
}

Bytes Vault::localPurposeKey(std::string_view label) const {
    Algorithm hmac(BCRYPT_SHA256_ALGORITHM, BCRYPT_ALG_HANDLE_HMAC_FLAG);
    auto context = context_ + std::string(label) + "|" + device_;
    Bytes result(32);
    require(BCryptHash(hmac.value, const_cast<PUCHAR>(key_.data()), static_cast<ULONG>(key_.size()),
        reinterpret_cast<PUCHAR>(context.data()), static_cast<ULONG>(context.size()),
        result.data(), static_cast<ULONG>(result.size())) >= 0);
    return result;
}

Path Vault::aiSettingsFile() const {
    const auto space = store_ ? store_->identity() : id(str(header_, "spaceID"));
    return (store_ ? profile_ : file_.parent_path()) / (L"bookmark-ai-" + wide(space) + L".dpapi");
}

namespace {
// 跨篇归纳可随时重建，单独使用库和设备绑定的认证加密，避免影响模型设置和同步历史。
const std::string digestContext = "bookmark-ai-digests-v1";
constexpr size_t digestLimit = 4 * 1024 * 1024;
bool validDigest(const Json& value) {
    return value.contains("themes") && value.at("themes").is_array() &&
           value.contains("differences") && value.at("differences").is_array();
}
}

Json Vault::aiDigests() const {
    try {
        const auto file = aiSettingsFile().replace_extension(L".digests");
        if (!std::filesystem::exists(file) || std::filesystem::file_size(file) > digestLimit) return Json::array();
        auto key = localPurposeKey(digestContext);
        Wipe erase{key};
        auto data = unseal(key, readFile(file), digestContext);
        if (data.is_array() && data.size() <= 8) return data;
    } catch (const std::exception&) {
        // 丢失、损坏或已更换密钥都按未命中处理，下一次成功归纳时原子替换。
    }
    return Json::array();
}

Json Vault::loadAIDigest(const Bytes& fingerprint) const {
    if (fingerprint.size() != 32) return {};
    const auto tag = hex(fingerprint);
    for (const auto& row : aiDigests())
        if (row.contains("key") && row.at("key") == tag && row.contains("digest") && validDigest(row.at("digest")))
            return row.at("digest");
    return {};
}

bool Vault::saveAIDigest(const Bytes& fingerprint, const Json& digest) const {
    if (fingerprint.size() != 32 || !validDigest(digest)) return false;
    try {
        const auto file = aiSettingsFile().replace_extension(L".digests");
        auto guard = lock(file);
        const auto tag = hex(fingerprint);
        Json rows = Json::array({{{"key", tag}, {"digest", digest}}});
        // 仅保留最近八个不同组合，计入数组分隔符及 GCM 的随机数和认证标签。
        size_t size = rows.dump().size() + 28;
        if (size > digestLimit) return false;
        for (auto& row : aiDigests()) {
            if (!row.contains("key") || row.at("key") == tag) continue;
            size += row.dump().size() + 1;
            if (rows.size() >= 8 || size > digestLimit) break;
            rows.push_back(std::move(row));
        }
        auto key = localPurposeKey(digestContext);
        Wipe erase{key};
        writeAtomic(file, crypt(true, key, serialized(rows), digestContext));
        return true;
    } catch (const std::exception&) {
        // 单篇摘要已经提交，辅助缓存写入失败不应让调用者重放整个事务。
        return false;
    }
}

Json Vault::aiProfiles() const {
    auto file = aiSettingsFile();
    if (!std::filesystem::exists(file)) return {{"selected", "openai"}, {"profiles", Json::object()}};
    auto bytes = readFile(file);
    DATA_BLOB in{static_cast<DWORD>(bytes.size()), bytes.data()}, clear{};
    auto key = localPurposeKey("bookmark-ai-settings");
    Wipe wipeKey{key};
    DATA_BLOB entropy{static_cast<DWORD>(key.size()), key.data()};
    require(CryptUnprotectData(&in, nullptr, &entropy, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &clear),
            "无法读取此 Windows 用户的模型设置。");
    auto config = Json::parse(clear.pbData, clear.pbData + clear.cbData, nullptr, false);
    SecureZeroMemory(clear.pbData, clear.cbData);
    LocalFree(clear.pbData);
    require(config.is_object(), "模型设置损坏。");
    // 旧版只有一个兼容接口配置，保留其完整地址和同一服务绑定的密钥。
    if (!config.contains("profiles") && config.contains("endpoint"))
        return {{"selected", "openai"}, {"profiles", {{"openai", std::move(config)}}}};
    require(config.contains("selected") && config.at("profiles").is_object(), "模型设置损坏。");
    auto& profiles = config["profiles"];
    if (profiles.contains("custom") && (config["selected"] == "custom" || !profiles.contains("openai")))
        profiles["openai"] = profiles.at("custom");
    if (config["selected"] == "custom") config["selected"] = "openai";
    return config;
}

AISettings Vault::loadAISettings(std::string provider) const {
    const auto saved = aiProfiles();
    if (provider.empty()) provider = str(saved, "selected");
    if (provider == "custom") provider = "openai";
    const auto& profiles = saved.at("profiles");
    if (!profiles.contains(provider)) return {"", "", "", provider};
    const auto& config = profiles.at(provider);
    return {str(config, "endpoint"), str(config, "model"), str(config, "key"), provider};
}

void Vault::saveAISettings(const AISettings& value) const {
    auto guard = lock(aiSettingsFile());
    auto profiles = aiProfiles();
    auto provider = value.provider == "custom" ? "openai" : value.provider;
    profiles["selected"] = provider;
    profiles["profiles"][provider] = {
        {"endpoint", value.endpoint}, {"model", value.model}, {"key", value.key}};
    auto bytes = profiles.dump();
    Wipe wipeConfig{bytes};
    DATA_BLOB in{static_cast<DWORD>(bytes.size()), reinterpret_cast<BYTE*>(bytes.data())}, sealed{};
    auto key = localPurposeKey("bookmark-ai-settings");
    Wipe wipeKey{key};
    DATA_BLOB entropy{static_cast<DWORD>(key.size()), key.data()};
    // 两种模式都必须提供只有已解锁收藏夹才能派生的 256 位秘密。无用户配置的系统会话使用本机保护。
    if (!CryptProtectData(&in, L"PBsync AI", &entropy, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &sealed)) {
        require(CryptProtectData(&in, L"PBsync AI", &entropy, nullptr, nullptr,
                                 CRYPTPROTECT_UI_FORBIDDEN | CRYPTPROTECT_LOCAL_MACHINE, &sealed),
                "无法保护本机模型设置。");
    }
    Bytes data(sealed.pbData, sealed.pbData + sealed.cbData);
    LocalFree(sealed.pbData);
    writeAtomic(aiSettingsFile(), data);
}

Json Vault::attachments(std::string_view id) const {
    std::lock_guard guard(stateMutex_);
    if(!store_) throw Fault("请选择统一保险库。");
    return store_->revision(state_.at("kind")=="bookmarks",id).at("item").at("attachments");
}
Bytes Vault::attachment(std::string_view id,std::string_view attachment,std::string_view expected) const {
    // 只在取修订时占用会话锁，后续按这份不可变清单读取，避免逐块下载阻塞其他条目。
    const auto row=[&] {
        std::lock_guard guard(stateMutex_);
        if(!store_) throw Fault("请选择统一保险库。");
        return store_->revision(state_.at("kind")=="bookmarks",id);
    }();
    require(expected.empty() ? !row.at("deleted").get<bool>() : row.at("id")==expected,
            "条目已变化，请重新打开附件。");
    for(const auto& part:row.at("item").at("attachments"))
        if(part.at("id")==attachment) return attachmentBlocks::read(*store_,part);
    throw Fault("附件不存在。");
}
void Vault::attach(std::string_view id,std::string_view attachment,std::string name,const Bytes& data) {
    std::lock_guard guard(stateMutex_);
    if(!store_) throw Fault("请选择统一保险库。");
    const bool books=state_.at("kind")=="bookmarks";
    const auto base=store_->generation();
    auto prior=store_->revision(books,id);
    require(!prior.at("deleted").get<bool>(),"请先恢复已删除条目。");
    auto item=prior.at("item");
    putAttachment(*store_,item.at("attachments"),attachment,name,data);
    auto state=state_; append(state,item,&prior,false);
    const auto& rev=state.at("revisions").back();
    store_->commit(books,base,std::span(&rev,1));
}

void Vault::changeAttachments(std::string_view itemID, std::string_view revision, std::span<const AttachmentChange> files) {
    std::lock_guard guard(stateMutex_);
    writable();
    require(store_ && state_.at("kind") != "bookmarks" && !files.empty(), "请选择密码条目和附件。");
    const auto generation = store_->generation();
    const auto prior = store_->revision(false, itemID);
    require(!prior.at("deleted").get<bool>(), "请先恢复已删除条目。");
    require(prior.at("id") == revision, "条目已变化，请核对最新附件。");
    auto item = prior.at("item");
    applyAttachmentChanges(*store_, item.at("attachments"), files);
    auto next = state_;
    append(next, item, &prior, false);
    commitChanges(std::move(next), state_.at("revisions").size(), generation);
}

void Vault::remove(std::string_view itemID) {
    std::lock_guard guard(stateMutex_);
    writable();
    const auto generation = store_ ? store_->generation() : 0;
    auto base = state_;
    if (store_) {
        auto row = store_->revision(state_.at("kind") == "bookmarks", itemID);
        if (row.at("item").at("kind") == "folder") base = snapshot();
        else base.at("revisions").push_back(std::move(row));
    }
    auto next = base;
    auto current = latest(base);
    auto target = currentRevision(current, itemID);
    require(target->at("deleted") == false);
    require(state_["kind"] != "bookmarks" || !bookmarkRoot(id(itemID)), "内置收藏夹不能删除。");
    std::set<std::string> deleting{std::string(itemID)};
    if (target->at("item").at("kind") == "folder") {
        size_t count;
        do {
            count = deleting.size();
            for (const auto& [key, row] : current) {
                if (row->at("deleted") == false && deleting.contains(parentID(row->at("item")))) deleting.insert(key);
            }
        } while (count != deleting.size());
    }
    for (const auto& key : deleting) {
        const auto row = current.at(key);
        append(next, row->at("item"), row, true);
    }
    commitChanges(std::move(next), base.at("revisions").size(), generation);
}

void Vault::recover(std::string_view itemID) {
    std::lock_guard guard(stateMutex_);
    writable();
    const auto generation = store_ ? store_->generation() : 0;
    auto base = state_;
    if (store_) {
        auto row = store_->revision(state_.at("kind") == "bookmarks", itemID);
        if (state_.at("kind") == "bookmarks") addAncestors(base, *store_, parentID(row.at("item")));
        base.at("revisions").push_back(std::move(row));
    }
    auto next = base;
    auto current = latest(base);
    auto target = currentRevision(current, itemID);
    require(target->at("deleted") == true);
    Json restored = target->at("item");
    // 旧版本的顶层墓碑不参与批量迁移，到实际恢复时才写入工具栏父身份。
    if (state_.at("kind") == "bookmarks" && !bookmarkRoot(id(itemID)) &&
        (parentID(restored).empty() || (store_ && visibleParent(restored, current).empty())))
        restored["parentID"] = bookmarkToolbar;
    append(next, restored, target, false);
    commitChanges(std::move(next), base.at("revisions").size(), generation);
}

void Vault::move(std::string_view itemID, int offset) {
    std::lock_guard guard(stateMutex_);
    writable();
    require(state_["kind"] == "bookmarks" && (offset == -1 || offset == 1));
    require(!bookmarkRoot(id(itemID)), "内置收藏夹不能移动。");
    const auto generation = store_ ? store_->generation() : 0;
    auto base = snapshot();
    auto next = base;
    const auto current = latest(base);
    const auto target = entry(*currentRevision(current, itemID), current, false);
    require(!target.deleted);
    auto siblings = sortedEntries(current, false);
    std::erase_if(siblings, [&](const Entry& row) { return row.parent != target.parent; });
    auto source = std::find_if(siblings.begin(), siblings.end(), [&](const Entry& row) { return row.id == itemID; });
    if ((offset < 0 && source == siblings.begin()) || (offset > 0 && source + 1 == siblings.end())) return;
    std::iter_swap(source, source + offset);
    int64_t order = 0;
    for (const auto& row : siblings) {
        if (row.order != order) {
            auto previous = current.at(row.id);
            Json item = previous->at("item");
            item["order"] = order;
            append(next, item, previous, false);
        }
        ++order;
    }
    commitChanges(std::move(next), base.at("revisions").size(), generation);
}

void Vault::placeBookmark(std::string_view itemID, std::string_view oldParent, std::string_view folder,
                          std::string_view anchor, bool after) {
    std::lock_guard guard(stateMutex_);
    writable();
    require(state_.at("kind") == "bookmarks" && !folder.empty() && !bookmarkRoot(itemID), "此项目不能移动。");
    const auto generation = store_ ? store_->generation() : 0;
    const auto base = snapshot();
    const auto current = latest(base);
    const auto source = entry(*currentRevision(current, itemID), current, false);
    require(!source.deleted && (source.kind == "bookmark" || source.kind == "folder") && source.parent == oldParent,
            "项目位置已变化，请重新拖动。");
    auto moved = current.at(source.id)->at("item");
    moved["parentID"] = std::string(folder);
    require(visibleParent(moved, current) == folder, "不能移入此文件夹。");

    auto rows = sortedEntries(current, false);
    std::erase_if(rows, [&](const Entry& row) { return row.parent != folder || row.id == source.id; });
    auto position = rows.end();
    if (!anchor.empty()) {
        position = std::find_if(rows.begin(), rows.end(), [&](const Entry& row) { return row.id == anchor; });
        require(position != rows.end(), "目标位置已变化，请重新拖动。");
        if (after) ++position;
    }
    // 已在落点时无需写修订，即使目录已有稀疏或重复排序值也保留原样。
    auto less = [](const Entry& a, const Entry& b) { return std::tie(a.order,a.id) < std::tie(b.order,b.id); };
    if (source.parent == folder && (position == rows.begin() || less(*std::prev(position),source)) &&
        (position == rows.end() || less(source,*position))) return;
    auto next = base;
    // 追加、置顶或落在稀疏排序区间时只写源条目；没有整数空位时才重排目标目录。
    std::optional<int64_t> available;
    if (rows.empty()) {
        available = 0;
    } else if (position == rows.end()) {
        if (rows.back().order < INT64_MAX) available = rows.back().order + 1;
    } else if (position == rows.begin()) {
        if (position->order > INT64_MIN) available = position->order - 1;
    } else {
        const auto before = std::prev(position)->order;
        const auto middle = std::midpoint(before, position->order);
        if (middle > before) available = middle;
    }
    if (available) {
        moved["order"] = *available;
        append(next, moved, current.at(source.id), false);
    } else {
        rows.insert(position, source);
        int64_t order = 0;
        for (const auto& row : rows) {
            if (row.order != order || row.parent != folder) {
                const auto* previous = current.at(row.id);
                auto item = row.id == source.id ? moved : previous->at("item");
                item["order"] = order;
                append(next, item, previous, false);
            }
            ++order;
        }
    }
    // 本地库与远端共用一次带代次的提交，父目录和兄弟顺序一起生效。
    commitChanges(std::move(next), base.at("revisions").size(), generation);
}

namespace {
Json browserProjection(const Json& state) {
    auto current = latest(state);
    Json items = Json::array(), removed = Json::array();
    for (const auto& [identity, revision] : current) {
        if (revision->at("deleted") == true) {
            if (!bookmarkRoot(identity)) removed.push_back(identity);
            continue;
        }
        const auto& item = revision->at("item");
        auto order = signedNumber(item.at("order"));
        require(order >= -(1LL << 53) + 1 && order <= (1LL << 53) - 1, "收藏夹排序超过浏览器支持的范围。");
        const auto parent = displayParent(item, current, identity);
        // 扩展只需要书签结构和网址，不传备注、附件或来源附加数据。
        items.push_back(Json{{"id", identity}, {"kind", item.at("kind")}, {"title", item.at("title")},
            {"parentID", parent.empty() ? Json() : Json(parent)}, {"order", order}, {"urls", item.at("urls")}});
    }
    return Json{{"items", items}, {"deleted", removed}, {"name", state.at("name")}};
}

void checkBrowserSize(const Json& snapshot) {
    // Chromium 的本机消息响应上限为 1 MiB，给响应包装、认证标签和 Base64 留出空间。
    require(snapshot.dump().size() <= 760 * 1024, "收藏夹超过浏览器单次响应上限，本次没有写入。");
}
}

Bytes Vault::browserPairingKey(bool authorize, std::string_view channel) const {
    std::lock_guard stateGuard(stateMutex_);
    require(state_["kind"] == "bookmarks", "浏览器仅能配对收藏夹空间。");
    require(channel.empty() || channel == "edge" || channel == "chrome" || channel == "firefox", "未知浏览器。");
    const std::string scope = channel.empty() ? "" : "-" + std::string(channel);
    auto file = (store_ ? profile_ : file_.parent_path()) / ("bookmarks-pairing" + scope + ".grant");
    auto grant = localPurposeKey("browser-grant" + scope);
    Wipe clear{grant};
    if (authorize) {
        auto guard = lock(file);
        writeAtomic(file, grant);
    } else {
        std::error_code error;
        require(std::filesystem::file_size(file, error) == grant.size() && !error && readFile(file) == grant,
            "请在 Gsync 的「同步」页连接此浏览器。");
    }
    // 授权文件和配对密钥使用不同域。授权文件无法用来算出配对密钥。
    return localPurposeKey("browser-pairing" + scope);
}

Json Vault::browserSnapshot() const {
    std::lock_guard guard(stateMutex_);
    require(state_["kind"] == "bookmarks", "浏览器仅能读取收藏夹空间。");
    auto result = browserProjection(snapshot());
    checkBrowserSize(result);
    return result;
}

std::pair<Json, bool> Vault::browserApply(const Json& updates, const Json& removed, const Json& baselines) {
    std::lock_guard guard(stateMutex_);
    writable();
    require(state_["kind"] == "bookmarks", "浏览器仅能写入收藏夹空间。");
    require(updates.is_array() && removed.is_array() && baselines.is_object() &&
        updates.size() <= 50000 && removed.size() <= 50000,
        "收藏夹更新格式无效。");
    const auto generation = store_ ? store_->generation() : 0;
    auto base = snapshot();
    auto next = base;
    const auto current = latest(base);
    std::set<std::string> seen, deleting;
    bool changed = false;

    for (const auto& update : updates) {
        const auto identity = id(str(update, "id"));
        require(seen.insert(identity).second, "收藏夹更新包含重复条目。");
        const auto kind = str(update, "kind");
        require(kind == "bookmark" || kind == "folder", "浏览器只能同步收藏和目录。");
        const auto& urls = update.at("urls");
        require(urls.is_array() && (kind == "folder" ? urls.empty() :
            (urls.size() == 1 && urls[0].is_string() && !urls[0].get_ref<const std::string&>().empty())),
            "收藏条目的网址无效。");
        auto found = current.find(identity);
        const Json* previous = found == current.end() ? nullptr : found->second;
        Json item = previous ? previous->at("item") : Json{
            {"id", identity}, {"kind", kind}, {"fields", Json::object()}, {"notes", ""},
            {"tags", Json::array()}, {"attachments", Json::array()}, {"sourceData", Json::object()}};
        require(item.at("kind") == kind, "条目类型已变化。");
        auto parent = parentID(update);
        const auto order = signedNumber(update.at("order"));
        const auto* root = bookmarkRoot(identity);
        const auto baseline = baselines.find(identity);
        const bool compare = previous && baseline != baselines.end();
        if (root) {
            require(kind == "folder", "浏览器内置目录身份无效。");
            // 缺少此原生根的旧扩展可能上传其普通目录映射；保留库中的系统身份。
            if (!parent.empty() && previous) continue;
            require(parent.empty() && str(update.at("fields"), "browserRoot") == root->role, "浏览器内置目录身份无效。");
            item["fields"]["browserRoot"] = root->role;
            item["title"] = root->title;
            item["order"] = root->order;
        } else {
            if (!compare || baseline->at("title") != update.at("title")) item["title"] = update.at("title");
            if (!compare || baseline->at("order") != order) item["order"] = order;
            if (compare && parent == parentID(*baseline)) parent = parentID(item);
            if (parent.empty()) parent = bookmarkToolbar;
        }
        if (!compare || baseline->at("urls") != urls) {
            if (urls.empty()) item["urls"] = urls;
            else item["urls"][0] = urls[0];
        }
        if (parent != parentID(item)) {
            if (parent.empty()) item.erase("parentID");
            else item["parentID"] = parent;
        }
        if (!previous || previous->at("deleted") == true || item != previous->at("item")) {
            append(next, item, previous, false);
            changed = true;
        }
    }

    for (const auto& raw : removed) {
        auto identity = id(raw.get<std::string>());
        require(!seen.contains(identity) && deleting.insert(identity).second, "收藏夹更新同时包含不一致的删除记录。");
    }

    const auto proposed = latest(next);
    std::set<std::string> retain;
    for (const auto& [_, revision] : proposed) {
        if (revision->at("deleted") == false && !deleting.contains(id(str(revision->at("item"), "id")))) {
            auto parent = parentID(revision->at("item"));
            // 保留仍有未删除子项的目录，防止浏览器的旧快照吞掉另一端新增。
            while (deleting.contains(parent) && retain.insert(parent).second) {
                auto found = proposed.find(parent);
                if (found == proposed.end()) break;
                parent = parentID(found->second->at("item"));
            }
        }
    }
    for (const auto& identity : deleting) {
        if (bookmarkRoot(identity) || retain.contains(identity)) continue;
        auto entry = current.find(identity);
        if (entry != current.end() && entry->second->at("deleted") == false) {
            append(next, entry->second->at("item"), entry->second, true);
            changed = true;
        }
    }

    auto snapshot = browserProjection(next);
    checkBrowserSize(snapshot);
    if (changed) commitChanges(std::move(next), base.at("revisions").size(), generation);
    return {std::move(snapshot), changed};
}

SyncResult Vault::sync(Storage& storage) {
    SyncResult committed{};
    sync(storage, committed);
    return committed;
}

void Vault::sync(Storage& storage, SyncResult& committed) { exchange(storage, true, committed); }

void Vault::exchange(Storage& storage, bool upload, SyncResult& committed) {
    require(!store_, "请从首页连接服务器后打开远程保险库。");
    committed = {};
    auto remote = state(storage.read("space.gsync"));
    const bool bookmarks = remote["kind"] == "bookmarks";
    {
        std::lock_guard guard(stateMutex_);
        writable();
        require(remote["retired"] == false && remote["kind"] == state_["kind"] && remote["generation"] == state_["generation"],
            "同步空间已冻结或版本已变化。");
    }
    auto names = storage.list();
    auto incoming = records(remote);
    for (const auto& name : names) {
        if (name.ends_with(".pbop")) add(incoming, operation(storage.read(name), name, bookmarks));
    }
    for (const auto& [_, revision] : incoming) {
        for (const auto& ref : revision["item"]["attachments"]) {
            if (optional(ref, "remoteSize")) require(names.contains(id(str(ref, "id")) + ".pbatt"), "远端附件缺失。");
        }
    }

    Records merged;
    {
        // 网络等待期间用户可能已经编辑。持锁读取最新修订并原子落盘，上传使用独立快照。
        std::lock_guard guard(stateMutex_);
        merged = records(state_);
        auto count = merged.size();
        for (const auto& [_, revision] : incoming) add(merged, revision);
        chain(merged, bookmarks);
        const auto downloaded = merged.size() - count;
        if (downloaded || !localDigest_) {
            auto next = state_;
            next["revisions"] = Json::array();
            for (const auto& [_, revision] : merged) next["revisions"].push_back(revision);
            if (normalizeBookmarkTree(next, id(str(header_, "spaceID")))) merged = records(next);
            persist(std::move(next));
            committed.downloaded = downloaded;
        }
    }
    if (!upload) return;
    std::vector<const Json*> pending;
    for (const auto& [key, revision] : merged) if (!incoming.contains(key)) pending.push_back(&revision);
    std::sort(pending.begin(), pending.end(), [](const Json* a, const Json* b) { return priority(*a) < priority(*b); });

    for (const auto revision : pending) {
        for (const auto& ref : (*revision)["item"]["attachments"]) {
            if (!optional(ref, "remoteSize")) continue;
            auto name = id(str(ref, "id")) + ".pbatt";
            require(names.contains(name), "远端缺少附件，待上传修改仍保存在本机。");
            auto clear = crypt(false, key_, storage.read(name), context_ + name);
            Wipe erase{clear};
            require(clear.size() == nonnegative(ref.at("remoteSize")) && hex(digest(clear)) == str(ref, "digest"));
        }
        auto revisionID = id(str(*revision, "id"));
        auto name = revisionID + ".pbop";
        Json object{{"id", revision->at("id")}, {"spaceID", header_.at("spaceID")}, {"keyEpoch", header_.at("keyEpoch")},
            {"sealed", base64(crypt(true, key_, serialized(*revision), context_ + "operation:" + revisionID))}};
        if (!storage.create(name, serialized(object))) require(equivalent(*revision, operation(storage.read(name), name, bookmarks)));
        ++committed.uploaded;
    }
}
}
