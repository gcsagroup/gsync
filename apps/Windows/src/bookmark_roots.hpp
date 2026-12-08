#pragma once
// 收藏夹的系统目录按跨浏览器协议 UUID 识别。用户创建的同名目录仍是普通目录。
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
}
