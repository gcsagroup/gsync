// 只构造临时目录树，验证原生 Windows 列表的选择、可见序列与损坏输入边界。
#include "bookmark_folder_tree.hpp"

namespace {
pb::Entry folder(std::string id, std::string parent = {}) {
    pb::Entry result;
    result.kind = "folder";
    result.title = result.id = std::move(id);
    result.parent = std::move(parent);
    return result;
}
}

int main() {
    pb::BookmarkFolderTree tree;
    auto removed = folder("removed");
    removed.deleted = true;
    // 重复身份形成回边时不得再展开，叶节点不能将下一个同级误报为子目录。
    const std::vector<pb::Entry> entries = {folder("a"), folder("b", "a"), folder("c", "b"),
        folder("a", "c"), folder("b", "a"), folder("d"), folder(""), removed};
    tree.rebuild(entries);
    if (tree.all().size() != 4 || tree.find("removed") || !tree.find("a") || !tree.find("c")) return 1;
    if (tree.firstChildOf(*tree.find("a")) != tree.find("b") || tree.firstChildOf(*tree.find("c"))) return 2;
    std::string current = "c";
    if (!tree.toggle(*tree.find("a"), current) || current != "a") return 3;
    tree.rebuild(entries);
    const auto rows = tree.visibleRows();
    if (rows.size() != 2 || rows[0].branch != pb::FolderBranch::collapsed || rows[1].id != "d") return 4;
    tree.reveal(*tree.find("c"));
    if (tree.visibleRows().size() != 4) return 5;

    // 重建后旧索引失效；深度达到上限时最后一行不提供越界的展开操作。
    std::vector<pb::Entry> chain;
    for (int i = 0; i < 100; ++i)
        chain.push_back(folder(std::to_string(i), i ? std::to_string(i - 1) : ""));
    tree.rebuild(chain);
    if (tree.find("a") || tree.all().size() != 97 || tree.firstChildOf(tree.all().back())) return 6;
    return 0;
}
