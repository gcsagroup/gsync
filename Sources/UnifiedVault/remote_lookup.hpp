#pragma once
// WebDAV 二级索引。清单只保存 256 个分片入口。站点或目录独占排序叶页；条目、历史和附件由主索引管理。
#include "vault_store.hpp"
#include <functional>

namespace pb {
class RemoteLookup {
    using Load = std::function<Json(const std::string&, const std::string&)>;
    using Save = std::function<std::string(const Json&, const std::string&)>;
    struct Group {
        Json bounds;
        std::map<std::string,Json> dirty;
    };
    Json& roots_;
    Load load_;
    Save save_;
    std::map<std::string,Json> shards_;
    std::map<std::string,Group> groups_;

    Json& shard(const std::string& prefix) {
        auto [it, fresh] = shards_.try_emplace(prefix);
        if (fresh) it->second = roots_.contains(prefix) ? load_(roots_.at(prefix),"lookup/"+prefix) : Json::object();
        return it->second;
    }
    Group& group(const std::string& id) {
        auto [it, fresh] = groups_.try_emplace(id);
        if (fresh) {
            auto& part = shard(id.substr(0,2));
            it->second.bounds = part.contains(id) ? load_(part.at(id),"group/"+id) : Json::object();
        }
        return it->second;
    }
    Json leaf(const Group& group, const std::string& id, const std::string& bound) {
        if (auto it = group.dirty.find(bound); it != group.dirty.end()) return it->second;
        return load_(group.bounds.at(bound),"rows/"+id);
    }
    static std::string lower(const Json& bounds, const std::string& key) {
        auto& map = bounds.get_ref<const Json::object_t&>();
        auto it = map.upper_bound(key);
        return it == map.begin() ? "" : std::prev(it)->first;
    }
public:
    RemoteLookup(Json& roots, Load load, Save save) : roots_(roots), load_(std::move(load)), save_(std::move(save)) {}
    // 有符号序号映射为定长无符号十六进制，字典序与各端 SQL 的 (position,id) 一致。
    static std::string key(int64_t order, std::string_view id) {
        auto n = static_cast<uint64_t>(order) ^ (uint64_t{1} << 63);
        std::string out(16,'0');
        for (int i=15;i>=0;--i,n>>=4) out[i]="0123456789abcdef"[n&15];
        return out + std::string(id);
    }
    // 仅在获胜版本改变摘要时触及叶页。分裂保留左侧下界，删除空页时无需重写相邻页。
    void change(const std::string& id, const Json& row, bool remove) {
        auto& g = group(id);
        const auto k = key(row.at("order"),row.at("id").get_ref<const std::string&>());
        auto bound = lower(g.bounds,k);
        if (!g.bounds.contains(bound)) {
            if (remove) return;
            g.bounds[bound]=""; g.dirty[bound]=Json::object();
        }
        if (!g.dirty.contains(bound)) g.dirty[bound] = leaf(g,id,bound);
        auto& page = g.dirty.at(bound);
        if (remove) {
            page.erase(k);
            if (page.empty()) { g.bounds.erase(bound); g.dirty.erase(bound); }
        } else {
            page[k]=row;
            if (page.size()>48) {
                auto mid = std::next(page.begin(),24);
                auto pivot=mid.key(); Json right=Json::object();
                for (auto it=mid; it!=page.end(); ++it) right[it.key()]=it.value();
                page.erase(mid,page.end());
                g.bounds[pivot]=""; g.dirty.emplace(pivot,std::move(right));
            }
        }
    }
    std::vector<Json> query(const std::string& id, const PageAfter& after, size_t limit) {
        auto& g=group(id); const auto k=key(after.order,after.id);
        auto bound=lower(g.bounds,k);
        std::vector<Json> rows;
        for (const auto& [start,_] : g.bounds.items()) {
            if (start<bound) continue;
            for (auto page=leaf(g,id,start); const auto& [pos,row] : page.items()) {
                if (pos<=k) continue;
                rows.push_back(row);
                if (rows.size()==limit) return rows;
            }
        }
        return rows;
    }
    // 先写不可变叶页和目录，调用者再用原 ETag 一次发布所有新入口。
    void flush() {
        for (auto& [id,g] : groups_) {
            for (auto& [bound,rows] : g.dirty) g.bounds[bound]=save_(rows,"rows/"+id);
            auto& part=shard(id.substr(0,2));
            if (g.bounds.empty()) part.erase(id);
            else part[id]=save_(g.bounds,"group/"+id);
        }
        for (auto& [prefix,part] : shards_) {
            if (part.empty()) roots_.erase(prefix);
            else roots_[prefix]=save_(part,"lookup/"+prefix);
        }
    }
};
}
