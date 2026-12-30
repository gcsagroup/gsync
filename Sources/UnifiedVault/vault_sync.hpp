#pragma once
// 单次双向交换的差异计划。按条目比较因果历史，不以两端独立增长的库代次或文件时间判断新旧。
#include "sql_vault.hpp"
#include "attachment_blocks.hpp"
#include "vault_platform.hpp"
#include <set>
#include <string_view>

namespace pb::sync {
// 与直连提交采用同一决胜顺序。只借用原行中的字符串做即时比较，避免排序时反复分配。
inline auto priority(const Json& row, const char* revision="id") {
    const auto& time=row.at("time");
    return std::tuple(time.at("milliseconds").get<int64_t>(),time.at("counter").get<uint64_t>(),
                      std::string_view(row.at("deviceID").get_ref<const std::string&>()),
                      std::string_view(row.at(revision).get_ref<const std::string&>()));
}

// 返回借用 rows 的修订索引。两端均允许空历史表示条目不存在，但有历史就必须指定当前修订。
// 先建完整索引再核对父链，不依赖 SQL 或远端块的读取顺序，失败时不得开始传输本条目的附件。
inline std::map<std::string,Json*> checkedHistory(const std::string& id, const std::string& head,
                                                  std::vector<Json>& rows) {
    std::map<std::string,Json*> versions;
    for(auto& row:rows) {
        const auto& rev=row.at("id").get_ref<const std::string&>();
        if(rev.empty() || row.at("item").at("id")!=id || !versions.emplace(rev,&row).second)
            throw Fault("同步条目历史不一致。");
        const auto& time=row.at("time");
        const auto& millis=time.at("milliseconds");
        const auto& counter=time.at("counter");
        if(!millis.is_number_integer() || (millis.is_number_unsigned() && millis.get<uint64_t>()>INT64_MAX) ||
           !counter.is_number_integer() || (!counter.is_number_unsigned() && counter.get<int64_t>()<0) ||
           !row.at("deviceID").is_string())
            throw Fault("同步条目的逻辑时钟无效。");
    }
    if(head.empty() ? !rows.empty() : !versions.contains(head)) throw Fault("缺少当前修订，无法同步。");
    for(const auto& row:rows) {
        const auto& parents=row.at("parents");
        if(!parents.is_array()) throw Fault("同步条目的父修订列表无效。");
        std::set<std::string_view> seen;
        for(const auto& parent:parents) {
            const auto& key=parent.get_ref<const std::string&>();
            const auto it=versions.find(key);
            if(it==versions.end() || (parents.size()>1 && !seen.insert(key).second) ||
               priority(*it->second)>=priority(row)) throw Fault("同步条目的父修订无效。");
        }
    }
    return versions;
}

// 引用只在原存储有效。跨库比较前统一成摘要，上传前再换成该 WebDAV 库中的密文对象名。
inline void normalize(Json& row) {
    for(auto& part:row.at("item").at("attachments"))
        for(auto& chunk:part.at("chunks")) chunk["ref"]=chunk.at("digest");
}

// 每轮交换独占两端快照，暂存下载的修订直到条件提交结束。
class Exchange {
public:
    Exchange(SqlVault& local, RevisionStore& remote) : local_(local), remote_(remote) {}

    // 两边都读完并校验条目身份后才交换其不可变块。普通文本更新复用远端已有附件。
    void compare(bool books, const std::string& id, const std::string& localHead, const std::string& remoteHead,
                 std::vector<Json> remoteRows) {
        auto localRows=local_.itemHistory(id);
        const auto here=checkedHistory(id,localHead,localRows);
        const auto there=checkedHistory(id,remoteHead,remoteRows);
        for(auto& row:localRows) normalize(row);
        for(auto& row:remoteRows) {
            auto found=here.find(row.at("id").get_ref<const std::string&>());
            if(found!=here.end()) {
                auto copy=row;
                normalize(copy);
                if(copy!=*found->second) throw Fault("同一修订内容不同，已停止同步。");
                for(const auto& part:row.at("item").at("attachments"))
                    for(const auto& chunk:part.at("chunks")) refs_[chunk.at("digest")]=chunk.at("ref");
            }
        }
        std::vector<Json*> outgoing;
        for(const auto& [rev,row]:here)
            if(!there.contains(rev)) outgoing.push_back(row);
        // 先父后子，顺序与远端同批提交一致。移动修订内容之前记录决胜结果。
        std::sort(outgoing.begin(),outgoing.end(),[](auto a,auto b){return priority(*a)<priority(*b);});
        auto winner=remoteHead.empty()?nullptr:there.at(remoteHead);
        if(!outgoing.empty() && (!winner || priority(*winner)<priority(*outgoing.back()))) winner=outgoing.back();
        if(winner && winner->at("id")!=localHead) winners_[id]={books,winner->at("id").get<std::string>()};
        for(const auto& [rev,row]:there) {
            if(here.contains(rev)) continue;
            transfer(*row,remote_,local_,false);
            missing_.push_back(std::move(*row));
        }
        for(auto row:outgoing) {
            transfer(*row,local_,remote_,true);
            uploads[books].push_back(std::move(*row));
        }
    }

    // 在远端条件写入成功后才公布下载结果，重试按修订身份去重。
    bool apply(int64_t generation) {
        local_.importRevisions(generation,missing_,winners_);
        return !winners_.empty();
    }
    std::vector<Json> uploads[2];
private:
    void transfer(Json& row, RevisionStore& from, RevisionStore& to, bool upload) {
        for(auto& part:row.at("item").at("attachments")) {
            auto data=attachmentBlocks::read(from,part);
            struct Wipe { Bytes& bytes; ~Wipe(){ secureClear(bytes.data(),bytes.size()); } } wipe{data};
            size_t offset=0;
            for(auto& chunk:part.at("chunks")) {
                const auto digest=chunk.at("digest").get<std::string>();
                const auto size=chunk.at("size").get<size_t>();
                if(!refs_.contains(digest) || !upload) {
                    Bytes bytes(data.begin()+offset,data.begin()+offset+size);
                    Wipe wipeBlock{bytes};
                    auto ref=to.putChunk(digest,bytes);
                    if(upload) refs_[digest]=ref;
                    else refs_[digest]=chunk.at("ref").get<std::string>();
                }
                chunk["ref"]=upload?refs_.at(digest):digest;
                offset+=size;
            }
        }
    }
    SqlVault& local_;
    RevisionStore& remote_;
    std::vector<Json> missing_;
    SqlVault::Heads winners_;
    std::map<std::string,std::string> refs_;
};
}
