// 在内存位图上走实际控件绘制路径，验证不同 DPI 的边缘覆盖率、文本色彩与列表行坐标。
#include "edit_hint.hpp"
#include "vault_landing.hpp"
#include "library_view.hpp"
#include "sidebar_navigation.hpp"
#include <cstdio>
#include <set>
#include <stdexcept>

namespace {
using namespace pb::ui;

void require(bool condition, const char* contract) {
    if (!condition) throw std::runtime_error(contract);
}

// 使用真彩 DIB，避免无桌面会话的默认内存 DC 将抗锯齿结果量化为单色。
class Surface {
    HDC dc_ = CreateCompatibleDC(nullptr);
    HBITMAP bitmap_{};
    HGDIOBJ previous_{};
public:
    Surface() {
        BITMAPINFO info{};
        info.bmiHeader = {sizeof(BITMAPINFOHEADER), 400, -160, 1, 32, BI_RGB, 0, 0, 0, 0, 0};
        void* data{};
        bitmap_ = CreateDIBSection(dc_, &info, DIB_RGB_COLORS, &data, nullptr, 0);
        if (!dc_ || !bitmap_) {
            if (bitmap_) DeleteObject(bitmap_);
            if (dc_) DeleteDC(dc_);
            throw std::runtime_error("create true-color surface");
        }
        previous_ = SelectObject(dc_, bitmap_);
    }
    ~Surface() {
        SelectObject(dc_, previous_);
        DeleteObject(bitmap_);
        DeleteDC(dc_);
    }
    HDC dc() const { return dc_; }
};

std::set<COLORREF> colorsIn(HDC dc, RECT area) {
    std::set<COLORREF> colors;
    for (int y = area.top; y < area.bottom; ++y)
        for (int x = area.left; x < area.right; ++x) colors.insert(GetPixel(dc, x, y));
    return colors;
}

void checkControls(HDC dc, int dpi) {
    Fonts fonts;
    fonts.set(dpi);
    auto px = [&](int n) { return fonts.px(n); };
    const RECT area{0, 0, px(160), px(40)};
    const int right = area.right - px(4), left = right - px(36);
    const int top = (area.bottom - px(20)) / 2, mid = top + px(20) / 2;
    // 两个开关共用绘制函数。验证背景与轨道、轨道与滑块分别有过渡色，切换和禁用仍可辨认。
    for (bool on : {false, true}) for (bool disabled : {false, true}) {
        fill(dc, area, paper);
        drawToggle(dc, area, fonts, L"定时同步", on, disabled);
        const COLORREF tone = disabled ? RGB(184,193,190) : on ? green : RGB(117,130,127);
        const int knob = on ? right - px(20) / 2 : left + px(20) / 2;
        const int opposite = on ? left + px(20) / 2 : right - px(20) / 2;
        require(GetPixel(dc, knob, mid) == white && GetPixel(dc, opposite, mid) == tone, "toggle state");
        const LONG end = on ? left : right - px(10);
        require(colorsIn(dc, {end, top, end + px(10), mid}).size() > 4, "track edge coverage");
        require(colorsIn(dc, {knob - px(7), top + px(3), knob, mid}).size() > 4, "knob edge coverage");
    }

    // 卡片和输入框的一像素描边保持锐利，圆角之外的背景以及零尺寸区域不可被改写。
    fill(dc, area, paper);
    RECT card{px(8), px(4), px(96), px(34)};
    roundBox(dc, card, px(16), white, green);
    roundBox(dc, {0, 0, 0, 0}, px(12), green, green);
    require(GetPixel(dc, card.left, card.top) == paper, "transparent corners");
    require(GetPixel(dc, px(24), card.top) == green && GetPixel(dc, px(24), card.top+1) == white,
            "one physical pixel border");
    require(colorsIn(dc, {card.left, card.top, card.left + px(8), card.top + px(8)}).size() > 5, "card edge coverage");

    // 模拟非首行的离屏原点和局部更新的裁剪。图标在正确的行内绘出，同时保留选中状态差异。
    for (bool active : {false, true}) {
        fill(dc, area, white);
        const auto saved = SaveDC(dc);
        const int offset = px(64);
        SetWindowOrgEx(dc, 0, offset, nullptr);
        RECT slot{0, offset, px(32), offset + px(32)};
        IntersectClipRect(dc, px(12), slot.top, slot.right, slot.bottom);
        drawCollectionIcon(dc, slot, dpi, active, RGB(0,0,0));
        RestoreDC(dc, saved);
        require(GetPixel(dc, px(10), px(13)) == white, "list clip");
        require(GetPixel(dc, px(16), px(13)) == (active ? RGB(0,0,0) : white), "list offset and selection");
        require(colorsIn(dc, {px(12), px(8), px(26), px(24)}).size() > 4, "diagonal coverage");
    }

    // 黑底白字的灰阶应有中间亮度，RGB 三个通道必须一致，避免文字和符号边缘出现彩边。
    for (const auto& [font, label] : {std::pair{fonts.bodyBold, L"定时同步"}, std::pair{fonts.body, L"WebDAV"},
                                      std::pair{fonts.icons, L"\uE72E\uE721"}, std::pair{fonts.captionSymbols, L"\uE8BB"}}) {
        fill(dc, area, RGB(0,0,0));
        draw(dc, label, area, font, white);
        const auto colors = colorsIn(dc, area);
        require(colors.size() > 3, "glyph edge coverage");
        for (auto color : colors)
            require(GetRValue(color) == GetGValue(color) && GetGValue(color) == GetBValue(color), "grayscale glyphs");
    }

    // 在实际按钮宽度内绘制完整中文标签，检查细笔画有灰阶过渡、无彩边，并留在按钮内侧。
    for (bool bold : {false, true}) {
        const RECT button{px(4), px(3), px(148), px(45)};
        fill(dc, {0, 0, button.right+1, button.bottom+1}, green);
        {
            // 擦底和描字期间目标仍是上一帧，提交时只替换按钮矩形，也覆盖截图的非零原点。
            ControlPaintBuffer buffer(dc, button);
            fill(buffer.dc(), button, white);
            draw(buffer.dc(), L"打开加密备份", button, bold ? fonts.bodyBold : fonts.body, RGB(0,0,0), DT_CENTER);
            require(GetPixel(dc, button.left, button.top) == green, "no intermediate button frame");
        }
        require(GetPixel(dc, button.left, button.top) == white &&
                GetPixel(dc, button.left-1, button.top) == green, "atomic button bounds");
        const auto shades = colorsIn(dc, button);
        if (shades.size() <= 16 || *shades.begin() >= RGB(32,32,32)) {
            std::fprintf(stderr, "button label at %d DPI, bold=%d: %zu shades, darkest=%06lx\n",
                         dpi, bold, shades.size(), static_cast<unsigned long>(*shades.begin()));
            throw std::runtime_error("button label stroke coverage");
        }
        for (auto color : shades)
            require(GetRValue(color) == GetGValue(color) && GetGValue(color) == GetBValue(color), "button label grayscale");
        require(colorsIn(dc, {button.left, button.top, button.left + px(5), button.bottom}).size() == 1 &&
                colorsIn(dc, {button.right - px(5), button.top, button.right, button.bottom}).size() == 1,
                "centered label margins");
    }
}

// 对照解锁框实际字号、行高与背景。原来的 GDI 路径在小字号下最多只有 16 个灰阶。
// 只使用合成字段和隐藏的原生编辑框，不读取或截取保险库窗口。
void checkFormText(HDC dc, int dpi) {
    Fonts f;
    f.set(dpi);
    auto px = [&](int n) { return f.px(n); };
    const RECT row{0, 0, px(180), px(22)};
    fill(dc, row, white);
    draw(dc, L"主密码或恢复密钥", row, f.small, RGB(0,0,0));
    const auto shades = colorsIn(dc, row);
    require(shades.size() > 16 && *shades.begin() < RGB(64,64,64), "unlock field label strokes");
    for (auto c : shades)
        require(GetRValue(c) == GetGValue(c) && GetGValue(c) == GetBValue(c), "field label grayscale");

    // 展示省略不改变原路径；文件名优先且 UTF-16 辅助平面字符不得截成半个。
    for (std::wstring original : {L"C:\\documents\\很长的资料目录\\备份文件.pbsync",
                                  L"https://vault.example/long-folder/备份文件.pbsync"}) {
        const auto shortPath=pb::compactLocation(dc,original,px(160),f.small);
        require(shortPath.starts_with(original.substr(0,3)) && shortPath.ends_with(L"备份文件.pbsync")
                && shortPath.find(L'…')!=shortPath.npos, "middle ellipsis preserves location");
        require(measureText(dc,shortPath,0,f.small).cx<=px(160), "shortened path fits");
        require(pb::compactLocation(dc,original,measureText(dc,original,0,f.small).cx,f.small)==original,
                "exact fit preserves full path");
    }
    const std::wstring emojiPath=L"C:\\📁📁📁📁📁📁📁📁📁📁📁📁.pbsync";
    for (int width : {1, 28, 60, 98, 128}) {
        auto value=pb::compactLocation(dc,emojiPath,px(width),f.small);
        for (size_t i=0;i<value.size();++i) {
            if (IS_HIGH_SURROGATE(value[i])) {
                require(++i<value.size() && IS_LOW_SURROGATE(value[i]),"split high surrogate");
            } else require(!IS_LOW_SURROGATE(value[i]),"split low surrogate");
        }
    }

    // 从真实编辑框取回字体，用原生 GDI 检查灰阶和行高；同时核对选区仍按原字符索引工作。
    const auto parent = CreateWindowW(L"STATIC", nullptr, WS_POPUP, 0, 0, row.right, f.inputLineHeight,
        nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    require(parent != nullptr, "create hidden field host");
    const auto edit = CreateWindowW(L"EDIT", L"搜索收藏夹 Aa8", WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL,
        0, 0, row.right, f.inputLineHeight, parent, nullptr, GetModuleHandleW(nullptr), nullptr);
    require(edit != nullptr, "create native edit");
    send(edit, WM_SETFONT, reinterpret_cast<WPARAM>(f.input), FALSE);
    send(edit, EM_SETSEL, 2, 4);
    require(send(edit, EM_GETSEL) == MAKELONG(2, 4), "native edit selection");
    send(edit, EM_SETSEL, 0, 0);
    const RECT field{0, 0, row.right, f.inputLineHeight};
    fill(dc, field, white);
    const int editDC = SaveDC(dc);
    SelectObject(dc, reinterpret_cast<HFONT>(send(edit, WM_GETFONT)));
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, RGB(0,0,0));
    const auto sample = textOf(edit);
    TextOutW(dc, 0, 0, sample.c_str(), static_cast<int>(sample.size()));
    RestoreDC(dc, editDC);
    const auto inputColors = colorsIn(dc, field);
    require(inputColors.size() > 4 && f.inputLineHeight >= px(16), "native edit antialiasing and line height");
    for (auto c : inputColors)
        require(GetRValue(c) == GetGValue(c) && GetGValue(c) == GetBValue(c), "native edit grayscale");
    // 使用实际 EDIT 的打印消息覆盖空字段提示，确保高对比灰阶渲染也用于密码框。
    SetWindowTextW(edit,L"");
    send(edit,EM_SETPASSWORDCHAR,L'●');
    setEditHint(edit,L"主密码或恢复密钥",true);
    fill(dc,field,white);
    send(edit,WM_PRINTCLIENT,reinterpret_cast<WPARAM>(dc),PRF_CLIENT);
    require(colorsIn(dc,field).size()>16,"native field cue coverage");
    DestroyWindow(parent);

    // 带省略号的列表行在非零原点内定位，局部刷新不能污染邻行或重绘被裁去的文字。
    fill(dc, row, white);
    const int saved = SaveDC(dc);
    const int offset = px(48);
    SetWindowOrgEx(dc, 0, offset, nullptr);
    IntersectClipRect(dc, px(22), offset, row.right, offset + row.bottom);
    draw(dc, L"收藏夹与密码库中的条目名称", {0, offset, px(78), offset + row.bottom}, f.body, ink);
    RestoreDC(dc, saved);
    require(colorsIn(dc, {0, 0, px(22), row.bottom}).size() == 1, "list text respects DC clip");
    require(colorsIn(dc, {px(22), 0, px(78), row.bottom}).size() > 16, "scrolled list text");
    require(colorsIn(dc, {px(78), 0, row.right, row.bottom}).size() == 1, "ellipsis stays inside column");

    // WebDAV 错误提示和同步卡片按同一字体测量与换行，第二行应当可见。
    const auto notice = L"请检查连接地址 再次连接";
    const auto wrapWidth = px(108);
    const auto single = measureText(dc, notice, 0, f.small);
    const auto wrapped = measureText(dc, notice, wrapWidth, f.small);
    require(single.cx > wrapWidth && wrapped.cy > single.cy, "wrapped notice measurement");
    const RECT bounds{0, 0, wrapWidth, wrapped.cy};
    fill(dc, bounds, white);
    drawTextBlock(dc, notice, bounds, f.small, ink, DT_WORDBREAK);
    require(colorsIn(dc, {0, single.cy, wrapWidth, wrapped.cy}).size() > 16, "wrapped notice visible");

    // 含表情的书签标题应与 Windows 的整段字体回退结果一致，避免多个表情变成同一个方框。
    const auto mixed = L"示例 \U0001F600";
    RECT reference = row;
    OffsetRect(&reference, 0, row.bottom);
    fill(dc, row, white);
    fill(dc, reference, white);
    draw(dc, mixed, row, f.body, ink);
    const int nativeDC = SaveDC(dc);
    SelectObject(dc, f.body);
    SetTextColor(dc, ink);
    SetBkMode(dc, TRANSPARENT);
    DrawTextW(dc, mixed, -1, &reference, DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | DT_END_ELLIPSIS);
    RestoreDC(dc, nativeDC);
    for (int y = 0; y < row.bottom; ++y)
        for (int x = 0; x < row.right; ++x)
            require(GetPixel(dc, x, y) == GetPixel(dc, x, reference.top+y), "mixed-script native fallback");
}

// 逐帧使用确定的时间，覆盖跨行、快速反向、延迟到帧，以及系统关闭动画或计时器失败后的直接落位。
void checkNavigation(int dpi) {
    SidebarSelection selection;
    const auto top = [&](Page page) { return MulDiv(SidebarSelection::rowTop(page), dpi, 96); };
    require(selection.pixelTop(dpi) == top(Page::bookmarks), "initial navigation selection");
    selection.select(Page::sync, 1000, true);
    int previous = selection.pixelTop(dpi);
    selection.advance(1032);
    const int moving = selection.pixelTop(dpi);
    require(moving > previous && moving < top(Page::passwords), "continuous first navigation frame");
    selection.advance(1080);
    previous = selection.pixelTop(dpi);
    require(previous > top(Page::passwords) && previous < top(Page::sync), "cross middle row");
    selection.select(Page::bookmarks, 1080, true);
    require(selection.pixelTop(dpi) == previous, "retarget from displayed frame");
    selection.advance(1096);
    require(selection.pixelTop(dpi) < previous && selection.pixelTop(dpi) > top(Page::bookmarks), "reverse navigation");
    selection.advance(1600);
    require(!selection.moving() && selection.pixelTop(dpi) == top(Page::bookmarks), "settle after delayed frame");
    selection.select(Page::sync, 1700, false);
    require(!selection.moving() && selection.pixelTop(dpi) == top(Page::sync), "reduced motion");
    selection.select(Page::passwords, 1800, true);
    selection.finish();
    require(!selection.moving() && selection.pixelTop(dpi) == top(Page::passwords), "timer failure fallback");
}

// 检查窄窗和常用窗宽，长标题在操作按钮前收束，选中条目后底部操作栏拥有独立空间。
void checkLibraryLayout(int dpi) {
    Fonts fonts;
    fonts.set(dpi);
    auto px = [&](int n) { return fonts.px(n); };
    for (int width : {980, 1160, 1440}) {
        LibraryView view;
        RECT frame{0, 0, px(width), px(590)};
        view.arrange(frame, px(208), px(400), fonts, false, false);
        require(view.search.right < view.add.left && view.add.right < view.lock.left, "toolbar spacing");
        require(view.search.left < view.edit.left && view.edit.right < view.search.right &&
                view.search.top <= view.edit.top && view.edit.bottom <= view.search.bottom, "native search field");
        require(view.heading.right > view.heading.left && view.heading.right < view.tools.left &&
                view.tools.right < view.trash.left, "folder title and tools");
        require(view.directory.right < view.panel.left && view.directory.bottom < view.newFolder.top,
                "directory column");
        const auto fullHeight = view.items.bottom;
        view.arrange(frame, px(208), px(400), fonts, true, true);
        require(view.heading.right < view.trash.left && view.items.top < view.items.bottom &&
                fullHeight - view.items.bottom >= px(40), "trash and selected row actions");
    }
}

// 首次打开、最近位置、错误与生物识别各自使用独立空间；缩放后按钮不得盖住凭据或路径。
void checkLandingLayout(int dpi) {
    Fonts fonts;
    fonts.set(dpi);
    RECT frame{0,0,fonts.px(980),fonts.px(590)};
    pb::VaultLanding card;
    for (bool recent : {false,true}) for (bool message : {false,true}) {
        card.arrange(frame,fonts,recent,recent,message);
        require(card.brand.bottom<card.heading.top && card.heading.bottom<card.progress.top &&
                std::abs(card.brand.left+card.brand.right-card.panel.left-card.panel.right)<=1 &&
                card.heading.left+card.heading.right==card.panel.left+card.panel.right, "centered brand above form");
        require(card.progress.left==card.panel.left+fonts.px(24) && card.progress.right==card.primary.right,
                "progress covers form width");
        require(card.panel.bottom<card.alternatives[0].top && card.alternatives[0].right<card.alternatives[1].left &&
                card.alternatives[1].bottom<frame.bottom, "landing links outside card");
        if (recent) {
            require(card.locationLabel.bottom<=card.location.top && card.location.top==card.browse.top &&
                    card.location.bottom==card.browse.bottom, "browse aligned with path text");
            require(card.location.right<card.browse.left && card.browse.bottom<card.password.top &&
                    card.password.top==card.primary.top && card.password.bottom==card.primary.bottom &&
                    card.password.right<card.primary.left && card.eye.right<card.password.right, "inline unlock alignment");
            require(card.hello.top>card.primary.bottom && (!message || card.feedback.top>card.hello.bottom),
                    "biometric and feedback spacing");
        } else require(card.primary.left==card.progress.left, "first open primary spans card");
    }
}
}

int wmain() {
    try {
        WindowGraphicsRuntime graphics;
        require(graphics.ready(), "start GDI+");
        Surface surface;
        for (int dpi : {96, 120, 144, 192}) {
            checkControls(surface.dc(), dpi);
            checkFormText(surface.dc(), dpi);
            checkNavigation(dpi);
            checkLandingLayout(dpi);
            checkLibraryLayout(dpi);
            std::printf("%d DPI passed\n", dpi);
        }
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
    return 0;
}
