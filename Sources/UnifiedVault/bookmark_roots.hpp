#pragma once
// 收藏夹的系统目录按跨浏览器协议 UUID 识别。用户创建的同名目录仍是普通目录。
#include "vault_store.hpp"
#include <array>
#include <string_view>

namespace pb {
struct BookmarkRoot {
    const char *id, *role, *title;
    int order;
    bool required;
};

inline constexpr std::array<BookmarkRoot, 4> bookmarkRoots{{
    {"62b3a4bb-4826-4856-8fb2-cff155b7d801", "toolbar", "收藏夹栏", 0, true},
    {"62b3a4bb-4826-4856-8fb2-cff155b7d802", "other", "其他收藏夹", 1, true},
    {"62b3a4bb-4826-4856-8fb2-cff155b7d803", "mobile", "移动设备书签", 2, false},
    {"62b3a4bb-4826-4856-8fb2-cff155b7d804", "menu", "书签菜单", 3, false}
}};
inline constexpr auto bookmarkToolbar = bookmarkRoots[0].id;

// 调用方传入已规范化的小写 UUID；未知身份交给普通条目的逻辑处理。
inline const BookmarkRoot* bookmarkRoot(std::string_view identity) {
    for (const auto& root : bookmarkRoots) if (identity == root.id) return &root;
    return nullptr;
}
// 创建时初始化两个固定收藏目录；根身份相同，修订属于本保险库。
inline Json initialBookmarks(const std::string& identity) {
    Json rows=Json::array();
    for(const auto& root:bookmarkRoots) if(root.required) {
        Json item={{"id",root.id},{"kind","folder"},{"title",root.title},{"order",root.order},{"notes",""},
            {"fields",{{"browserRoot",root.role}}},{"tags",Json::array()},{"urls",Json::array()},
            {"attachments",Json::array()},{"sourceData",Json::object()}};
        // 从保险库和系统目录的稳定身份派生初始修订，与 Windows 原有根目录协议一致。
        auto seed="PBsync|bookmark-roots-v1|"+identity+"|"+root.id+"|";
        auto hash=sha256(Bytes(seed.begin(),seed.end()));
        hash[6]=(hash[6]&15)|128; hash[8]=(hash[8]&63)|128;
        std::string uuid;
        for(size_t i=0;i<16;++i) {
            if(i==4 || i==6 || i==8 || i==10) uuid+='-';
            uuid+="0123456789abcdef"[hash[i]>>4]; uuid+="0123456789abcdef"[hash[i]&15];
        }
        rows.push_back({{"id",uuid},{"item",item},{"parents",Json::array()},{"deleted",false},
            {"time",{{"milliseconds",0},{"counter",0}}},{"deviceID","00000000-0000-0000-0000-000000000000"}});
    }
    return rows;
}
}
