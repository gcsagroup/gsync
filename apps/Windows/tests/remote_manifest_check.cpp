// 用临时本地库和合成内存对象服务核对站点索引、条件访问和清单回执，不连接真实 WebDAV。
#include "remote_vault.hpp"
#include "sql_vault.hpp"
#include <QTemporaryDir>
#include <iostream>

namespace {
using namespace pb;
void check(bool ok, const char* reason) {
    if (!ok) throw std::runtime_error(reason);
}

// 同一对象每次替换都会生成新标签。允许测试重放旧快照及模拟错误的无条件 304。
class MemoryObjects final : public VaultTransport {
public:
    std::map<std::string, ObjectResponse> objects;
    int version{}, fullReads{}, manifestReads{}, blockReads{};
    bool omitTag{}, invalid304{};

    ObjectResponse fetch(std::string_view name, std::string_view tag) override {
        auto found = objects.find(std::string(name));
        if (found == objects.end()) return {404};
        if (name == "manifest.pbv") {
            ++manifestReads;
            if (invalid304) return {304};
            if (tag != found->second.etag) ++fullReads;
        } else ++blockReads;
        if (tag == found->second.etag) return {304};
        return found->second;
    }
    ObjectResponse publish(std::string_view name, const Bytes& data, std::string_view tag) override {
        const std::string key(name);
        const auto old = objects.find(key);
        if (old == objects.end() ? !tag.empty() : old->second.etag != tag) return {412};
        const auto next = "\"" + std::to_string(++version) + "\"";
        objects[key] = {200, data, next};
        return {201, {}, omitTag ? "" : next};
    }
};

// 同一批记录在本地和远端必须按相同来源筛选，空来源不能代表所有未配置站点的登录项。
void checkSiteLookup() {
    QTemporaryDir temp;
    check(temp.isValid(), "无法创建测试目录");
    auto local = SqlVault::create(Path(temp.filePath("sites.gsync").toStdWString()), "synthetic-test-only");
    auto row = local->current(true).front();
    row["id"] = "10000000-1111-4111-8111-111111111111";
    auto& item = row["item"];
    item["id"] = "20000000-1111-4111-8111-111111111111";
    item["kind"] = "login";
    item["fields"] = Json{{"username", "synthetic"}};
    item["urls"] = Json::array();
    auto other = row;
    other["id"] = "30000000-1111-4111-8111-111111111111";
    other["item"]["id"] = "40000000-1111-4111-8111-111111111111";
    other["item"]["urls"] = Json::array({"https://Example.invalid:8443/login"});
    const Json records[] = {row, other};
    local->commit(false, local->generation(), records);
    auto remote = restoreRemoteVault(std::make_shared<MemoryObjects>(), "synthetic-test-only", *local);
    auto verify = [](const RevisionStore& store) {
        for (const auto* origin : {"", "http://example.invalid", "https://example.invalid",
                                   "https://example.invalid:8443/login"})
            check(store.site(origin).empty(), "无效来源或不同端口返回了登录项");
        const auto rows = store.site("https://example.invalid:8443");
        check(rows.size() == 1 && rows.front().username == "synthetic", "规范来源没有命中唯一登录项");
    };
    verify(*local);
    verify(*remote);
}

// 新开会话复用首次读取。上传成功后下一轮只探测一次，换成回退的独立会话也不能降低已确认代次。
void checkSyncReceipt() {
    QTemporaryDir temp;
    check(temp.isValid(), "无法创建测试目录");
    const auto path = Path(temp.filePath("local.gsync").toStdWString());
    auto local = SqlVault::create(path, "synthetic-test-only");
    auto transport = std::make_shared<MemoryObjects>();
    auto remote = restoreRemoteVault(transport, "synthetic-test-only", *local);
    const auto original = transport->objects.at("manifest.pbv");
    const auto first = local->generation();
    auto row = local->current(true).front();
    row["parents"] = Json::array({row.at("id")});
    row["id"] = "22222222-2222-4333-8444-555555555555";
    row["time"]["milliseconds"] = 1;
    local->commit(true, first, std::span(&row, 1));
    SyncProgress progress;
    const auto before = transport->manifestReads;
    check(!synchronizeVault(*local, *remote, progress, SyncManifest::justOpened), "单向上传不应改变本地显示");
    check(progress.local == local->generation() && progress.remote == 2, "未记录上传后的确认代次");
    check(transport->manifestReads == before + 2, "新开会话只需提交前后复核");
    const auto blocks = transport->blockReads;
    check(!synchronizeVault(*local, *remote, progress, SyncManifest::refresh), "未变更时不应导入");
    check(transport->manifestReads == before + 3 && transport->blockReads == blocks, "空闲轮次重复读取");
    transport->objects["manifest.pbv"] = original;
    auto stale = openRemoteVault(transport, "synthetic-test-only", false);
    bool refused = false;
    try { synchronizeVault(*local, *stale, progress, SyncManifest::justOpened); } catch (const Fault&) { refused = true; }
    check(refused && progress.remote == 2, "重开连接时接受了旧清单");
}

void checkManifest() {
    auto transport = std::make_shared<MemoryObjects>();
    auto store = openRemoteVault(transport, "synthetic-test-only", true);
    const auto first = transport->objects.at("manifest.pbv");
    check(store->generation() == 1 && transport->fullReads == 0, "未复用提交返回的标签");
    auto row = store->current(true).front();
    row["parents"] = Json::array({row.at("id")});
    row["id"] = "11111111-2222-4333-8444-555555555555";
    row["time"]["milliseconds"] = 1;
    store->commit(true, 1, std::span(&row, 1));
    const int reads = transport->blockReads;
    check(store->confirmed(UnconfirmedCommit(row.at("id").get<std::string>(), 1)), "无法确认当前提交");
    check(!store->confirmed(UnconfirmedCommit("missing", 1)) && reads == transport->blockReads,
          "核对回执读取了基线前的历史");
    check(!store->confirmed(UnconfirmedCommit("missing", 0)) && transport->blockReads > reads,
          "窗口内应检查上一代清单");
    const auto second = transport->objects.at("manifest.pbv");
    transport->objects["manifest.pbv"] = first;
    bool refused = false;
    try { store->generation(); } catch (const Fault&) { refused = true; }
    check(refused, "接受了回退的清单");
    transport->objects["manifest.pbv"] = second;
    check(store->generation() == 2 && transport->fullReads == 1, "回退污染了已确认的清单或标签");

    auto missing = std::make_shared<MemoryObjects>();
    missing->omitTag = true;
    auto untagged = openRemoteVault(missing, "synthetic-test-only", true);
    missing->invalid304 = true;
    refused = false;
    try { untagged->generation(); } catch (const Fault&) { refused = true; }
    check(refused, "无条件请求错误接受了 304");
    missing->invalid304 = false;
    check(untagged->generation() == 1 && missing->fullReads == 1, "缺少提交标签时没有完整回读");
}
}

int main() {
    try { checkManifest(); checkSyncReceipt(); checkSiteLookup(); }
    catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
