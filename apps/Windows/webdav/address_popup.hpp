#pragma once
// 监听地址弹层保留原生列表的输入、滚动与辅助功能，仅调整它与表单的对齐和边缘。
#include "window_controls.hpp"

namespace pb::davhost {
class AddressPopup {
    HWND combo_{};
    RECT field_{};
    int gap_{};
    int committed_ = CB_ERR;

    void align(WINDOWPOS& pos) const {
        if ((pos.flags & SWP_NOMOVE) || IsRectEmpty(&field_)) return;
        RECT anchor = field_;
        MapWindowPoints(GetParent(combo_), nullptr, reinterpret_cast<POINT*>(&anchor), 2);
        MONITORINFO monitor{sizeof(monitor), {}, {}, 0};
        if (!GetMonitorInfoW(MonitorFromRect(&anchor, MONITOR_DEFAULTTONEAREST), &monitor)) return;
        const RECT& work = monitor.rcWork;
        RECT existing{};
        GetWindowRect(pos.hwnd, &existing);
        const int height = (pos.flags & SWP_NOSIZE) ? existing.bottom-existing.top : pos.cy;
        const int width = (pos.flags & SWP_NOSIZE) ? existing.right-existing.left : anchor.right-anchor.left;
        if (!(pos.flags & SWP_NOSIZE)) pos.cx = width;
        // 尊重系统计算的上弹或下弹方向；靠近工作区边界时优先让全部选项可见。
        pos.x = std::clamp<LONG>(anchor.left, work.left, std::max(work.left, work.right-width));
        const LONG y = pos.y < anchor.top ? anchor.top-height-gap_ : anchor.bottom+gap_;
        pos.y = std::clamp(y, work.top, std::max(work.top, work.bottom-height));
    }

    static LRESULT CALLBACK procedure(HWND list, UINT msg, WPARAM w, LPARAM l, UINT_PTR id, DWORD_PTR data) {
        auto& self = *reinterpret_cast<AddressPopup*>(data);
        if (msg == WM_WINDOWPOSCHANGING) self.align(*reinterpret_cast<WINDOWPOS*>(l));
        if (msg == WM_NCDESTROY) RemoveWindowSubclass(list, procedure, id);
        const auto result = DefSubclassProc(list, msg, w, l);
        if (msg == WM_NCPAINT) {
            // 仅覆盖一像素非客户区边线；原生滚动条和系统阴影仍由 Windows 绘制。
            RECT bounds{};
            GetWindowRect(list, &bounds);
            OffsetRect(&bounds, -bounds.left, -bounds.top);
            if (auto dc = GetWindowDC(list)) {
                HIGHCONTRASTW contrast{sizeof(contrast), 0, nullptr};
                const bool high = SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(contrast), &contrast, 0)
                                  && (contrast.dwFlags & HCF_HIGHCONTRASTON);
                SetDCBrushColor(dc, high ? GetSysColor(COLOR_WINDOWTEXT) : RGB(170, 190, 182));
                FrameRect(dc, &bounds, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
                ReleaseDC(list, dc);
            }
        }
        return result;
    }
public:
    // 与组合框在同一 UI 线程、同一宿主生命周期内使用；旧版 Windows 自动使用原生弹层外沿。
    bool attach(HWND combo) {
        combo_ = combo;
        COMBOBOXINFO info{sizeof(info), {}, {}, 0, nullptr, nullptr, nullptr};
        if (!GetComboBoxInfo(combo, &info) || !SetWindowSubclass(info.hwndList, procedure, 1, reinterpret_cast<DWORD_PTR>(this)))
            return false;
        const auto corner = DWMWCP_ROUNDSMALL;
        DwmSetWindowAttribute(info.hwndList, DWMWA_WINDOW_CORNER_PREFERENCE, &corner, sizeof(corner));
        return true;
    }
    // 使用主窗客户区坐标保存锚点，移动窗口后在弹出时重新换算屏幕坐标。
    void arrange(RECT field, const ui::Fonts& fonts) { field_ = field; gap_ = fonts.px(4); }
    void opened() { committed_ = static_cast<int>(ui::send(combo_, CB_GETCURSEL)); }
    void closed() { committed_ = CB_ERR; }
    int committed() const { return committed_; }
};
}
