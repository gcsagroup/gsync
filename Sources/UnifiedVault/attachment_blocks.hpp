#pragma once
// 附件正文独立于修订。清单保留整件和每块的 SHA-256，历史共享未修改的不可变块。
#include "vault_store.hpp"
namespace pb::attachmentBlocks {
constexpr size_t width=256*1024, maximum=10*1024*1024;
inline std::string hash(const Bytes& data) {
    std::string out;
    for(auto b:sha256(data)) { out+="0123456789abcdef"[b>>4]; out+="0123456789abcdef"[b&15]; }
    return out;
}
// 复用同一附件的块引用，使相同位置的局部替换或跨位置的重复块都无需重新上传。
inline Json create(RevisionStore& store,const std::string& id,const std::string& name,const Bytes& data,const Json& prior) {
    if(data.size()>maximum || name.empty() || name.size()>1024) throw Fault("附件名称无效或超过 10 MiB。");
    std::map<std::string,std::string> refs;
    if(prior.contains("chunks")) for(const auto& part:prior.at("chunks")) refs[part.at("digest")]=part.at("ref");
    Json chunks=Json::array();
    for(size_t pos=0;pos<data.size();pos+=width) {
        Bytes bytes(data.begin()+pos,data.begin()+std::min(data.size(),pos+width));
        auto digest=hash(bytes);
        if(!refs.contains(digest)) refs[digest]=store.putChunk(digest,bytes);
        chunks.push_back({{"digest",digest},{"ref",refs.at(digest)},{"size",bytes.size()}});
    }
    Json result={{"id",id},{"name",name},{"mediaType","application/octet-stream"},{"data",""},{"digest",hash(data)},{"chunks",chunks}};
    if(!data.empty()) result["remoteSize"]=data.size();
    return result;
}
inline Bytes read(const RevisionStore& store,const Json& metadata) {
    auto size=metadata.value("remoteSize",size_t{});
    const auto& chunks=metadata.at("chunks");
    if(size>maximum || !chunks.is_array() || chunks.size()!=(size+width-1)/width) throw Fault("附件块清单无效。");
    Bytes data; data.reserve(size);
    for(const auto& part:chunks) {
        const auto digest=part.at("digest").get<std::string>();
        auto block=store.getChunk(digest,part.at("ref"));
        if(block.size()!=std::min(width,size-data.size()) || part.at("size")!=block.size() || hash(block)!=digest)
            throw Fault("附件块校验失败。");
        data.insert(data.end(),block.begin(),block.end());
    }
    if(hash(data)!=metadata.at("digest").get<std::string>()) throw Fault("附件内容校验失败。");
    return data;
}
}
