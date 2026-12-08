#pragma once
// 主窗口侧栏的选中背景共用一个逻辑位置。原生按钮保留各自的点击、键盘焦点和辅助功能。
#include <windows.h>
#include <cmath>

namespace pb::ui {
enum class Page { bookmarks, passwords, sync };

class SidebarSelection {
    static constexpr int firstTop = 73, rowStep = 49;
    static constexpr unsigned durationMs = 180;
    double top_ = firstTop, from_ = firstTop;
    int target_ = firstTop;
    ULONGLONG started_{};

public:
    static constexpr int faceHeight = 45;
    static constexpr int rowTop(Page page) { return firstTop + rowStep * static_cast<int>(page); }
    static constexpr int rowBottom(Page page) { return rowTop(page) + rowStep; }

    // 连续点选时从最后一次绘制的位置改向。起点、终点均为逻辑像素，跨屏时可直接按新 DPI 绘制。
    void select(Page page, ULONGLONG now, bool animate) {
        from_ = top_;
        target_ = rowTop(page);
        started_ = now;
        if (!animate) finish();
    }

    void finish() { top_ = target_; }
    bool moving() const { return top_ != target_; }
    int pixelTop(int dpi) const { return static_cast<int>(std::lround(top_ * dpi / 96.0)); }

    // 按经过时间缓出，消息延迟时直接追到正确帧，末帧精确停在目标行。
    void advance(ULONGLONG now) {
        if (!moving()) return;
        const auto elapsed = now - started_;
        if (elapsed >= durationMs) { finish(); return; }
        const double remaining = 1.0 - static_cast<double>(elapsed) / durationMs;
        top_ = target_ + (from_ - target_) * remaining * remaining;
    }
};
}
