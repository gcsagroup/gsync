#pragma once
// Windows「连接与备份」页共用的绘制与布局。操作仍由原生按钮分发，视图只读宿主传入的状态。
#include "window_controls.hpp"
#include <array>

namespace pb::ui {
struct SyncView {
    static constexpr auto title = L"连接与备份";
    static constexpr COLORREF vaultSurface = RGB(229, 240, 234);
    struct BrowserRow { std::wstring_view name, status; };
    RECT vault{}, location{}, connect{}, browserTitle{}, browsers{}, backupTitle{}, backup{}, recovery{}, feedback{};
    std::array<RECT, 3> rows{}, pair{};

    // 紧凑高度下减小行距，三行浏览器和两个数据保护入口始终具有独立的点击区域。
    void arrange(RECT area, const Fonts& f) {
        const auto px = [&](int n) { return f.px(n); };
        const bool compact = area.bottom - area.top < px(560);
        const int left = area.left, right = std::min<int>(area.right, left + px(1050));
        const int gap = px(compact ? 12 : 20), rowHeight = px(compact ? 46 : 56);
        vault = {left, area.top + px(46), right, area.top + px(compact ? 120 : 134)};
        const int middle = (vault.top + vault.bottom) / 2;
        connect = {right - px(148), middle - px(17), right - px(18), middle + px(17)};
        location = {left + px(70), middle, connect.left - px(14), middle + px(24)};
        browserTitle = {left, vault.bottom + gap, right, vault.bottom + gap + px(32)};
        browsers = {left, browserTitle.bottom + px(4), right, browserTitle.bottom + px(4) + 3 * rowHeight};
        for (int i = 0; i < 3; ++i) {
            int top = browsers.top + i * rowHeight, y = top + (rowHeight - px(32)) / 2;
            rows[i] = {left + px(18), top, right - px(18), top + rowHeight};
            pair[i] = {rows[i].right - px(76), y, rows[i].right, y + px(32)};
        }
        backupTitle = {left, browsers.bottom + gap, right, browsers.bottom + gap + px(32)};
        const int top = backupTitle.bottom + px(4), height = px(compact ? 66 : 76);
        const int center = left + (right - left) / 2;
        backup = {left, top, center - px(5), top + height};
        recovery = {center + px(5), top, right, top + height};
        feedback = {left, backup.bottom + px(4), right, area.bottom};
    }

    // 存储来源、配对回执和备份结果取自当前保险库。路径由宿主按实际可用宽度省略。
    void paint(HDC dc, const Fonts& f, bool remote, std::wstring_view path,
               const std::array<BrowserRow, 3>& devices, std::wstring_view message) const {
        const auto px = [&](int n) { return f.px(n); };
        roundBox(dc, vault, px(20), vaultSurface, vaultSurface);
        const int mid = (vault.top + vault.bottom) / 2;
        RECT icon{vault.left + px(16), mid - px(20), vault.left + px(56), mid + px(20)};
        roundBox(dc, icon, px(14), white, white);
        draw(dc, L"\uE72E", icon, f.icons, greenDark, DT_CENTER);
        draw(dc, remote ? L"WebDAV 保险库" : L"本地保险库",
             {location.left, mid - px(25), location.right, mid}, f.section, ink);
        draw(dc, path, location, f.small, secondary);

        draw(dc, L"浏览器书签", browserTitle, f.section, ink);
        draw(dc, L"首次连接会合并双方书签", browserTitle, f.caption, secondary, DT_RIGHT);
        roundBox(dc, browsers, px(18), white, border);
        for (size_t i = 0; i < devices.size(); ++i) {
            const RECT row = rows[i];
            const int statusLeft = row.left + std::min<int>(px(208), (row.right - row.left) / 3);
            if (i) fill(dc, {row.left, row.top, row.right, row.top + 1}, border);
            draw(dc, devices[i].name, {row.left, row.top, statusLeft - px(8), row.bottom}, f.bodyBold, ink);
            draw(dc, devices[i].status, {statusLeft, row.top, pair[i].left - px(10), row.bottom}, f.small, secondary);
        }
        draw(dc, L"备份与恢复", backupTitle, f.section, ink);
        drawTextBlock(dc, message, feedback, f.caption, secondary, DT_WORDBREAK);
    }

    // 数据保护入口整块可点击，控件的原生名称与卡片标题一致。
    static void paintTool(const DRAWITEMSTRUCT& item, const Fonts& f, bool key, COLORREF ground) {
        const RECT r = item.rcItem;
        const bool pressed = item.itemState & ODS_SELECTED, disabled = item.itemState & ODS_DISABLED;
        fill(item.hDC, r, ground);
        roundBox(item.hDC, r, f.px(18), pressed ? tint : white, border);
        int mid = (r.top + r.bottom) / 2, left = r.left + f.px(52), right = r.right - f.px(12);
        draw(item.hDC, key ? L"\uE8D7" : L"\uE896",
             {r.left + f.px(12), r.top, left - f.px(8), r.bottom}, f.icons, disabled ? secondary : green, DT_CENTER);
        draw(item.hDC, textOf(item.hwndItem), {left, mid - f.px(22), right, mid}, f.bodyBold, disabled ? secondary : ink);
        draw(item.hDC, key ? L"验证主密码并保存密钥" : L"导出加密副本，或从备份恢复",
             {left, mid, right, mid + f.px(22)}, f.caption, secondary);
    }
};
}
