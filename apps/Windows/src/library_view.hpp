#pragma once
// 已解锁资料库的排版与图形。所有坐标均来自当前窗口的 DPI，只接收可显示的列表摘要。
#include "window_controls.hpp"
#include "library_list.hpp"

namespace pb::ui {
inline constexpr COLORREF libraryRail = RGB(233, 241, 237), libraryGround = RGB(245, 248, 246);
inline constexpr COLORREF librarySelection = RGB(218, 235, 225);

// 搜索框与原生 EDIT 共用边界。目录标题、操作和列表也从同一面板定位，缩放后仍对齐。
struct LibraryView {
    RECT search{}, edit{}, add{}, lock{}, status{};
    RECT panel{}, heading{}, count{}, tools{}, trash{}, items{}, directory{}, newFolder{};

    void arrange(RECT frame, int sidebar, int split, const Fonts& fonts, bool selection, bool inTrash,bool iconActions=false) {
        auto px = [&](int n) { return fonts.px(n); };
        const int edge = frame.right - px(24), top = px(frameContentTop + 4);
        if (iconActions) {
            // 搜索与新建归入条目列表；右边的阅读区可以从窗口顶部直接展示当前条目。
            add={split-px(57),top,split-px(19),top+px(38)};
            lock={sidebar-px(53),px(19),sidebar-px(15),px(57)};
            search={sidebar+px(20),top+px(52),split-px(19),top+px(90)};
            const int editTop=(search.top+search.bottom-fonts.inputLineHeight)/2;
            edit={search.left+px(34),editTop,search.right-px(10),editTop+fonts.inputLineHeight};
            status={sidebar+px(20),frame.bottom-px(38),split-px(16),frame.bottom-px(6)};
            return;
        }
        lock = {edge - px(68), top, edge, top + px(38)};
        add = {lock.left - px(122), top, lock.left - px(10), lock.bottom};
        const int searchWidth = std::clamp<int>((edge - sidebar) / 3, px(148), px(260));
        search = {add.left - px(12) - searchWidth, top, add.left - px(12), add.bottom};
        const int editTop = top + (search.bottom - top - fonts.inputLineHeight) / 2;
        edit = {search.left + px(36), editTop, search.right - px(12), editTop + fonts.inputLineHeight};
        status = {sidebar + px(26), top + px(39), edge, top + px(65)};

        panel = {split, top + px(82), edge, frame.bottom - px(20)};
        trash = {panel.right - px(100), panel.top + px(16), panel.right - px(14), panel.top + px(49)};
        tools = {trash.left - px(128), trash.top, trash.left - px(4), trash.bottom};
        heading = {panel.left + px(23), panel.top + px(12),
                   (inTrash ? trash.left : tools.left) - px(8), panel.top + px(40)};
        count = {heading.left, heading.bottom, heading.right, heading.bottom + px(21)};
        items = {panel.left + px(10), count.bottom + px(9), panel.right - px(10),
                 panel.bottom - px(selection ? 55 : 12)};
        directory = {sidebar + px(12), panel.top + px(45), split - px(12), frame.bottom - px(74)};
        newFolder = {sidebar + px(16), directory.bottom + px(10), split - px(16), frame.bottom - px(28)};
    }
};

// 箭头使用整行高度作为点击区域，绘制和命中共用 DPI 与缩进，叶目录保留相同的对齐空间。
inline RECT folderDisclosureRect(RECT row, int depth, const Fonts& fonts) {
    row.left += fonts.px(3 + std::min(depth, 4) * 13);
    row.right = row.left + fonts.px(18);
    return row;
}

// 收起时箭头朝右，展开时朝下，与键盘左右方向一致。
inline void drawFolderDisclosure(HDC dc, RECT slot, int dpi, FolderBranch branch, COLORREF tone) {
    if (branch == FolderBranch::leaf) return;
    Gdiplus::Graphics graphics(dc);
    shapes::configure(graphics);
    graphics.TranslateTransform((slot.left + slot.right) / 2.f, (slot.top + slot.bottom) / 2.f);
    graphics.ScaleTransform(dpi / 96.f, dpi / 96.f);
    if (branch == FolderBranch::expanded) graphics.RotateTransform(90.f);
    const Gdiplus::PointF points[]{{-2, -4}, {2, 0}, {-2, 4}};
    Gdiplus::Pen pen(shapes::color(tone), 1.5f);
    pen.SetLineJoin(Gdiplus::LineJoinRound);
    graphics.DrawLines(&pen, points, 3);
}

// 使用统一的矢量路径，避免文件夹字形在部分 Windows 图标字体中呈现为缺字方框。
inline void drawLibraryIcon(HDC dc, RECT slot, int dpi, bool folder, bool active, COLORREF tone) {
    Gdiplus::Graphics graphics(dc);
    shapes::configure(graphics);
    const float unit = dpi / 96.f;
    graphics.TranslateTransform((slot.left + slot.right) / 2.f, (slot.top + slot.bottom) / 2.f);
    graphics.ScaleTransform(unit, unit);
    Gdiplus::GraphicsPath path;
    if (folder) {
        const Gdiplus::PointF points[]{{-8,-5.5f},{-2,-5.5f},{0,-3},{8,-3},{8,6},{-8,6}};
        path.AddPolygon(points, 6);
    } else {
        const Gdiplus::PointF points[]{{-5.5f,-7.5f},{5.5f,-7.5f},{5.5f,7.5f},{0,4},{-5.5f,7.5f}};
        path.AddPolygon(points, 5);
    }
    Gdiplus::SolidBrush brush(shapes::color(tone));
    Gdiplus::Pen pen(shapes::color(tone), 1.5f);
    pen.SetLineJoin(Gdiplus::LineJoinRound);
    if (active) graphics.FillPath(&brush, &path);
    graphics.DrawPath(&pen, &path);
}

// 书签标题与原始网址左对齐。颜色区分目录与链接，选中项仍使用实心图形。
inline void drawBookmarkRow(HDC dc, RECT r, const Fonts& f, const LibraryRow& row, bool active) {
    const bool folder = row.kind == "folder";
    const COLORREF tile = folder ? RGB(248, 239, 219) : RGB(231, 239, 248);
    const COLORREF symbol = folder ? RGB(141, 97, 36) : RGB(57, 94, 140);
    const int mid = (r.top + r.bottom) / 2;
    RECT icon{r.left + f.px(9), mid - f.px(18), r.left + f.px(45), mid + f.px(18)};
    roundBox(dc, icon, f.px(18), tile, tile);
    drawLibraryIcon(dc, icon, f.dpi, folder, active, symbol);
    RECT title{icon.right + f.px(12), r.top, r.right - f.px(14), r.bottom};
    if (!row.subtitle.empty()) {
        title.top = mid - f.px(23);
        title.bottom = mid + f.px(2);
        draw(dc, row.subtitle, {title.left, title.bottom, title.right, mid + f.px(22)}, f.caption, secondary);
    }
    draw(dc, row.title, title, active ? f.bodyBold : f.body, ink);
}
}
