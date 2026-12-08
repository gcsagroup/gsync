#pragma once
// 客户区图标从 EXE 的多分辨率资源按实际显示尺寸选层；每个窗口独立持有生成的句柄。
#include <windows.h>
#include <commctrl.h>

namespace pb::ui {
class SizedIcon {
    int resource_, size_{};
    HICON icon_{};
public:
    explicit SizedIcon(int resource) : resource_(resource) {}
    SizedIcon(const SizedIcon&) = delete;
    SizedIcon& operator=(const SizedIcon&) = delete;
    ~SizedIcon() { if (icon_) DestroyIcon(icon_); }

    // DPI 或可用空间改变时更新图层。加载失败保留上次图标，首次失败可借用窗口类图标。
    void resize(int size) {
        if (size <= 0 || size == size_) return;
        HICON next{};
        if (SUCCEEDED(LoadIconWithScaleDown(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(resource_), size, size, &next))) {
            if (icon_) DestroyIcon(icon_);
            icon_ = next;
            size_ = size;
        }
    }
    HICON get(HICON fallback = nullptr) const { return icon_ ? icon_ : fallback; }
};
}
