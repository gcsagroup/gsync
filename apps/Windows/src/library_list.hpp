#pragma once
// 管理原生列表的可见行、选择和增删动画。这里只保存列表摘要，密码和备注不会进入动画缓存。
#include <windows.h>
#include <algorithm>
#include <optional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace pb {
// 仅目录栏的分支行有展开状态。叶目录和普通条目都不显示箭头。
enum class FolderBranch { leaf, expanded, collapsed };

struct LibraryRow {
    std::string id, kind;
    std::wstring title, subtitle;
    int indent{};
    FolderBranch branch{FolderBranch::leaf};
    bool operator==(const LibraryRow&) const = default;
};

// 数据以稳定 ID 匹配；离场期间保留绘制位置，但不再接受针对该行的操作。
class LibraryList {
public:
    const LibraryRow* at(size_t index) const {
        return index < rows_.size() ? &rows_[index] : nullptr;
    }

    std::optional<std::string> selection(HWND list) const {
        auto row = at(SendMessageW(list, LB_GETCURSEL, 0, 0));
        if (!row || leaving_.contains(row->id)) return {};
        return row->id;
    }

    void select(HWND list, const std::optional<std::string>& id) const {
        int index = -1;
        if (id) {
            auto pos = std::ranges::find(rows_, *id, &LibraryRow::id);
            if (pos != rows_.end()) index = static_cast<int>(pos - rows_.begin());
        }
        if (SendMessageW(list, LB_GETCURSEL, 0, 0) != index) SendMessageW(list, LB_SETCURSEL, index, 0);
    }

    // 只有当前视图内新增、删除的 ID 才参与过渡。页面切换、锁定和过滤直接交付最终内容。
    void update(HWND list, std::vector<LibraryRow> next, const std::optional<std::string>& selected, bool animate) {
        if (rows_ == next && (!active() || animate)) { select(list, selected); return; }
        entering_.clear();
        leaving_.clear();
        if (animate) {
            std::unordered_set<std::string> newIds;
            for (const auto& row : next) { newIds.insert(row.id); entering_.insert(row.id); }
            // 将离场行留在原来相邻的幸存行之前，使同时新增、删除时仍保持稳定顺序。
            std::unordered_map<std::string, std::vector<LibraryRow>> before;
            std::vector<LibraryRow> removed;
            for (const auto& row : rows_) {
                entering_.erase(row.id);
                if (!newIds.contains(row.id)) { leaving_.insert(row.id); removed.push_back(row); }
                else if (!removed.empty()) before[row.id].swap(removed);
            }
            if (!leaving_.empty()) {
                std::vector<LibraryRow> combined;
                combined.reserve(next.size() + leaving_.size());
                for (auto& row : next) {
                    if (auto it = before.find(row.id); it != before.end())
                        combined.insert(combined.end(), it->second.begin(), it->second.end());
                    combined.push_back(std::move(row));
                }
                combined.insert(combined.end(), removed.begin(), removed.end());
                next = std::move(combined);
            }
        }
        start_ = GetTickCount64();
        replace(list, std::move(next), selected);
    }

    bool active() const { return !entering_.empty() || !leaving_.empty(); }

    // 逐行水平移入或移出，按经过时间计算位置，低帧率桌面不会积压动画帧。
    int offset(const LibraryRow& row, int width) const {
        if (!active()) return 0;
        double t = std::min(1.0, static_cast<double>(GetTickCount64() - start_) / duration);
        if (entering_.contains(row.id)) return static_cast<int>(width * (1 - t) * (1 - t));
        if (leaving_.contains(row.id)) return -static_cast<int>(width * t * t);
        return 0;
    }

    void advance(HWND list, bool finish = false) {
        if (!active()) return;
        if (finish || GetTickCount64() - start_ >= duration) {
            auto selected = selection(list);
            auto remaining = rows_;
            std::erase_if(remaining, [&](const auto& row) { return leaving_.contains(row.id); });
            leaving_.clear();
            entering_.clear();
            if (remaining != rows_) replace(list, std::move(remaining), selected);
            else InvalidateRect(list, nullptr, FALSE);
            return;
        }
        RECT client{}, line{};
        GetClientRect(list, &client);
        for (int i = static_cast<int>(SendMessageW(list, LB_GETTOPINDEX, 0, 0)); i >= 0 && at(i); ++i) {
            if (SendMessageW(list, LB_GETITEMRECT, i, reinterpret_cast<LPARAM>(&line)) == LB_ERR || line.top >= client.bottom) break;
            if (entering_.contains(rows_[i].id) || leaving_.contains(rows_[i].id)) InvalidateRect(list, &line, FALSE);
        }
    }

private:
    static constexpr unsigned duration = 190;
    std::vector<LibraryRow> rows_;
    std::unordered_set<std::string> entering_, leaving_;
    ULONGLONG start_{};

    void replace(HWND list, std::vector<LibraryRow> next, const std::optional<std::string>& selected) {
        if (rows_ == next) {
            select(list, selected);
            InvalidateRect(list, nullptr, FALSE);
            return;
        }
        int top = static_cast<int>(SendMessageW(list, LB_GETTOPINDEX, 0, 0));
        if (top > 0 && at(top)) {
            auto anchor = std::ranges::find(next, rows_[top].id, &LibraryRow::id);
            if (anchor != next.end()) top = static_cast<int>(anchor - next.begin());
        }
        // WM_SETREDRAW(TRUE) 会给隐藏窗口加上 WS_VISIBLE，因此仅在原本显示的控件上配对调用。
        bool visible = (GetWindowLongPtrW(list, GWL_STYLE) & WS_VISIBLE) != 0;
        if (visible) SendMessageW(list, WM_SETREDRAW, FALSE, 0);
        // 保留两端未变的原生列表项，只替换中间实际变化的区间；一次提交滚动条和选择状态。
        size_t first = 0, oldEnd = rows_.size(), newEnd = next.size();
        auto sameItem = [&](size_t a, size_t b) {
            return rows_[a].id == next[b].id && rows_[a].title == next[b].title;
        };
        while (first < oldEnd && first < newEnd && sameItem(first, first)) ++first;
        while (oldEnd > first && newEnd > first && sameItem(oldEnd - 1, newEnd - 1)) { --oldEnd; --newEnd; }
        for (size_t i = oldEnd; i > first; --i) SendMessageW(list, LB_DELETESTRING, i - 1, 0);
        rows_ = std::move(next);
        for (size_t i = first; i < newEnd; ++i)
            SendMessageW(list, LB_INSERTSTRING, i, reinterpret_cast<LPARAM>(rows_[i].title.c_str()));
        select(list, selected);
        if (!rows_.empty()) SendMessageW(list, LB_SETTOPINDEX, std::clamp(top, 0, static_cast<int>(rows_.size()) - 1), 0);
        if (visible) {
            SendMessageW(list, WM_SETREDRAW, TRUE, 0);
            RedrawWindow(list, nullptr, nullptr, RDW_INVALIDATE | RDW_FRAME | RDW_ERASE);
        }
    }
};
}
