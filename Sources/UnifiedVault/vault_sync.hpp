#pragma once
// 单次双向交换的差异计划。按条目比较因果历史，不以两端独立增长的库代次或文件时间判断新旧。
#include "sql_vault.hpp"
#include "attachment_blocks.hpp"
#include "vault_platform.hpp"

namespace pb::sync {
// 与直连提交采用同一逻辑时钟及并发决胜顺序，未获胜的分支仍作为历史保留。
inline auto priority(const Json& row, const char* revision="id") {
    const auto& time=row.at("time");
    return std::tuple(time.at("milliseconds").get<int64_t>(),time.at("counter").get<uint64_t>(),
                      row.at("deviceID").get<std::string>(),row.at(revision).get<std::string>());
}

// 引用只在原存储有效。跨库比较前统一成摘要，上传前再换成该 WebDAV 库中的密文对象名。
inline void normalize(Json& row) {
    for(auto& part:row.at("item").at("attachments"))
        for(auto& chunk:part.at("chunks")) chunk["ref"]=chunk.at("digest");
}

class Exchange {
public:
    Exchange(SqlVault& local, RevisionStore& remote) : local_(local), remote_(remote) {}

    // 两边都读完并校验条目身份后才交换其不可变块。普通文本更新复用远端已有附件。
    void compare(bool books, const std::string& id, const std::string& localHead, const std::string& remoteHead,
                 std::vector<Json> remoteRows) {
        auto localRows=local_.itemHistory(id);
        std::map<std::string,Json*> here, there;
        for(auto& row:localRows) {
            normalize(row);
            here.emplace(row.at("id").get<std::string>(),&row);
        }
        for(auto& row:remoteRows) {
            const auto rev=row.at("id").get<std::string>();
            if(row.at("item").at("id")!=id || !there.emplace(rev,&row).second)
                throw Fault("远端条目历史不一致。");
            auto found=here.find(rev);
            if(found!=here.end()) {
                auto copy=row;
                normalize(copy);
                if(copy!=*found->second) throw Fault("同一修订内容不同，已停止同步。");
                for(const auto& part:row.at("item").at("attachments"))
                    for(const auto& chunk:part.at("chunks")) refs_[chunk.at("digest")]=chunk.at("ref");
            }
        }
        if((!localHead.empty() && !here.contains(localHead)) || (!remoteHead.empty() && !there.contains(remoteHead)))
            throw Fault("缺少当前修订，无法同步。");
        for(const auto& [rev,row]:there) {
            checkParents(*row,there);
            if(here.contains(rev)) continue;
            transfer(*row,remote_,local_,false);
            missing_.push_back(*row);
        }
        std::vector<Json*> outgoing;
        for(const auto& [rev,row]:here) {
            checkParents(*row,here);
            if(!there.contains(rev)) outgoing.push_back(row);
        }
        // 先父后子，顺序与远端同批提交一致。直接沿用提交后的获胜指针，避免把旧备份当作更新。
        std::sort(outgoing.begin(),outgoing.end(),[](auto a,auto b){return priority(*a)<priority(*b);});
        auto winner=remoteHead.empty()?nullptr:there.at(remoteHead);
        for(auto row:outgoing) {
            transfer(*row,local_,remote_,true);
            if(!winner || priority(*winner)<priority(*row)) winner=row;
            uploads[books].push_back(*row);
        }
        if(winner && winner->at("id")!=localHead) winners_[id]={books,winner->at("id").get<std::string>()};
    }

    // 在远端条件写入成功后才公布下载结果，重试按修订身份去重。
    bool apply(int64_t generation) {
        local_.importRevisions(generation,missing_,winners_);
        return !winners_.empty();
    }
    std::vector<Json> uploads[2];
private:
    static void checkParents(const Json& row,const std::map<std::string,Json*>& versions) {
        for(const auto& parent:row.at("parents")) {
            auto it=versions.find(parent.get<std::string>());
            if(it==versions.end() || priority(*it->second)>=priority(row)) throw Fault("同步条目的父修订无效。");
        }
    }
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
