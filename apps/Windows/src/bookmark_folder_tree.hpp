#pragma once
// Windows 收藏目录的会话视图。完整目录供移动和搜索定位，可见列表只投影展开的分支。
#include "library_list.hpp"
#include "vault.hpp"

namespace pb {
class BookmarkFolderTree {
public:
    // 先序存储使首个子目录紧跟在父目录之后。parent 是本次重建中的索引，根为 -1。
    struct Folder {
        std::string id;
        std::wstring title;
        int depth, parent;
        bool hasChildren;
    };

    // 同步或编辑后按稳定 ID 保留折叠状态。沿用目录遍历的深度上限，超过上限的边不提供展开操作。
    void rebuild(const std::vector<Entry>& entries) {
        std::unordered_map<std::string, std::vector<const Entry*>> children;
        for (const auto& entry : entries)
            if (entry.kind == "folder") children[entry.parent].push_back(&entry);
        std::erase_if(collapsed_, [&](const auto& id) { return !children.contains(id); });
        folders_.clear();
        auto visit = [&](auto&& self, const std::string& id, int depth, int parent) -> void {
            auto group = children.find(id);
            if (group == children.end()) return;
            for (const auto* entry : group->second) {
                const int index = static_cast<int>(folders_.size());
                const bool branch = depth < 96 && children.contains(entry->id);
                folders_.push_back({entry->id, wide(entry->title), depth, parent, branch});
                if (branch) self(self, entry->id, depth + 1, index);
            }
        };
        visit(visit, {}, 0, -1);
    }

    // 移动条目的目标始终来自完整目录。节点指针仅在下次重建前有效。
    const std::vector<Folder>& all() const { return folders_; }
    const Folder* find(const std::string& id) const {
        auto it = std::ranges::find(folders_, id, &Folder::id);
        return it == folders_.end() ? nullptr : &*it;
    }
    const Folder* parentOf(const Folder& node) const {
        return node.parent < 0 ? nullptr : &folders_[node.parent];
    }
    const Folder* firstChildOf(const Folder& node) const {
        return node.hasChildren ? &node + 1 : nullptr;
    }

    // 从内容列表或搜索结果打开目录时，只展开目标的祖先，保留旁支的折叠状态。
    void reveal(const Folder& node) {
        for (auto* parent = parentOf(node); parent; parent = parentOf(*parent)) collapsed_.erase(parent->id);
    }

    // 收起当前目录的祖先时，选择移到该祖先。返回值表示内容面板是否也需要切换。
    bool toggle(const Folder& node, std::string& current) {
        if (!node.hasChildren || collapsed_.erase(node.id)) return false;
        collapsed_.insert(node.id);
        const auto* selected = find(current);
        for (auto* parent = selected ? parentOf(*selected) : nullptr; parent; parent = parentOf(*parent)) {
            if (parent == &node) {
                current = node.id;
                return true;
            }
        }
        return false;
    }

    // 缩进在绘制时限宽。这里使用真实深度跳过整棵子树，深层目录折叠后仍能找回同级节点。
    std::vector<LibraryRow> visibleRows() const {
        std::vector<LibraryRow> rows;
        int foldedDepth = -1;
        for (const auto& folder : folders_) {
            if (foldedDepth >= 0 && folder.depth > foldedDepth) continue;
            const bool folded = folder.hasChildren && collapsed_.contains(folder.id);
            foldedDepth = folded ? folder.depth : -1;
            const auto branch = folded ? FolderBranch::collapsed : folder.hasChildren ? FolderBranch::expanded : FolderBranch::leaf;
            rows.push_back({folder.id, "folder", folder.title, {}, folder.depth, branch});
        }
        return rows;
    }

private:
    std::vector<Folder> folders_;
    std::unordered_set<std::string> collapsed_;
};
}
