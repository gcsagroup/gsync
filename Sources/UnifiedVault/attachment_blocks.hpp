#pragma once
// 附件正文独立于修订。清单保留整件和每块的 SHA-256，历史共享未修改的不可变块。
#include "vault_store.hpp"
#include <algorithm>
namespace pb::attachmentBlocks {
constexpr size_t width=256*1024, maximum=10*1024*1024;
// 附件清单使用跨端一致的小写十六进制内容摘要。
inline std::string hash(const Bytes& data) {
    std::string out;
    out.reserve(64);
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
    Json result={{"id",id},{"name",name},{"mediaType","application/octet-stream"},{"data",""},{"digest",hash(data)},{"chunks",std::move(chunks)}};
    if(!data.empty()) result["remoteSize"]=data.size();
    return result;
}
// 先核对整份清单再读取正文，防止浮点数或超宽整数被截断成合法长度。空文件可以省略长度。
inline size_t checkedSize(const Json& metadata) {
    if(metadata.contains("remoteSize") && !metadata.at("remoteSize").is_number_integer())
        throw Fault("附件大小无效。");
    const auto size=metadata.value("remoteSize",uint64_t{});
    const auto& chunks=metadata.at("chunks");
    if(size>maximum || !chunks.is_array() || chunks.size()!=(size+width-1)/width) throw Fault("附件块清单无效。");
    size_t remaining=static_cast<size_t>(size);
    for(const auto& part:chunks) {
        const auto count=std::min(width,remaining);
        if(!part.at("size").is_number_integer() || part.at("size")!=count ||
           !part.at("digest").is_string() || !part.at("ref").is_string()) throw Fault("附件块清单无效。");
        remaining-=count;
    }
    return static_cast<size_t>(size);
}

// 一次读取内只复用身份和引用均相同的已校验块。缓存保存输出偏移，不跨修订保留明文。
inline Bytes read(const RevisionStore& store,const Json& metadata) {
    Bytes data(checkedSize(metadata));
    std::map<std::pair<std::string_view,std::string_view>,size_t> offsets;
    size_t pos=0;
    for(const auto& part:metadata.at("chunks")) {
        const auto& digest=part.at("digest").get_ref<const std::string&>();
        const auto& ref=part.at("ref").get_ref<const std::string&>();
        const auto count=part.at("size").get<size_t>();
        const auto [it,first]=offsets.try_emplace(std::pair{std::string_view(digest),std::string_view(ref)},pos);
        if(first) {
            const auto block=store.getChunk(digest,ref);
            if(block.size()!=count || hash(block)!=digest) throw Fault("附件块校验失败。");
            std::copy(block.begin(),block.end(),data.begin()+pos);
        } else {
            // 末块可能不足一整块，不能截取前面整块的前缀来满足错误的长度声明。
            if(count!=width) throw Fault("附件块长度错误。");
            std::copy_n(data.begin()+it->second,count,data.begin()+pos);
        }
        pos+=count;
    }
    if(hash(data)!=metadata.at("digest").get<std::string>()) throw Fault("附件内容校验失败。");
    return data;
}
}
