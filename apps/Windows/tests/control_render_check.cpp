// 在内存位图上走实际控件绘制路径，验证不同 DPI 的边缘覆盖率、文本色彩与列表行坐标。
#include "edit_hint.hpp"
#include "vault_landing.hpp"
#include "vault_start_view.hpp"
#include "vault_create_page.hpp"
#include "vault_webdav_page.hpp"
#include "library_view.hpp"
#include "sidebar_navigation.hpp"
#include "sync_view.hpp"
#include "browser_guide_check.hpp"
#include "../webdav/service_controls.hpp"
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

// 用真实禁用 EDIT 的打印路径检验停服地址在各档 DPI 的行高和字芯对比度。
void checkServicePath(HDC dc,int dpi) {
    pb::davhost::ServiceFonts fonts;
    fonts.set(dpi);
    const RECT area{0,0,fonts.px(135),fonts.pathLineHeight};
    HWND host=CreateWindowW(L"STATIC",nullptr,WS_POPUP,0,0,area.right,area.bottom,nullptr,nullptr,nullptr,nullptr);
    require(host!=nullptr,"create path host");
    SetWindowSubclass(host,[](HWND hwnd,UINT msg,WPARAM w,LPARAM l,UINT_PTR,DWORD_PTR)->LRESULT {
        if (msg!=WM_CTLCOLORSTATIC) return DefSubclassProc(hwnd,msg,w,l);
        HDC target=reinterpret_cast<HDC>(w);
        SetTextColor(target,ink);
        SetDCBrushColor(target,pb::davhost::fieldColors(reinterpret_cast<HWND>(l),true).surface);
        return reinterpret_cast<LRESULT>(GetStockObject(DC_BRUSH));
    },1,0);
    HWND path=child(host,L"EDIT",L"/dav/work/",WS_CHILD|WS_DISABLED|ES_READONLY,1,fonts.path);
    place(path,0,0,area.right,area.bottom);
    pb::davhost::attachPathEdit(path);
    auto previous=SelectObject(dc,fonts.path);
    TEXTMETRICW metrics{};
    require(GetTextMetricsW(dc,&metrics) && metrics.tmHeight==area.bottom,"path uses measured native line height");
    SelectObject(dc,previous);
    fill(dc,area,white);
    send(path,WM_PRINTCLIENT,reinterpret_cast<WPARAM>(dc),PRF_CLIENT);
    const auto colors=colorsIn(dc,area);
    require(std::ranges::any_of(colors,[](COLORREF c){return std::max({GetRValue(c),GetGValue(c),GetBValue(c)})<90;}),
            "disabled address retains dark strokes");
    DestroyWindow(host);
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
                                      std::pair{fonts.icons, L"\uE72E\uE721"}, std::pair{fonts.captionSymbols, L"\uE922"}}) {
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

// 在实际标题按钮的离屏绘制路径中取样。分数缩放和弹窗的奇数高度下，四个叉臂都要清晰可见。
void checkCaptionButtons(HDC dc, int dpi) {
    Fonts fonts;
    fonts.set(dpi);
    const int ids[]{SC_CLOSE, SC_MAXIMIZE, SC_MINIMIZE};
    int index = 0, right = 300;
    pb::layoutCaptionButtons(right, fonts, [&](int id, RECT slot) {
        require(index < 3 && id == ids[index++] && slot.right == right, "caption buttons meet edge to edge");
        require(slot.right - slot.left == fonts.px(46) && slot.bottom == fonts.px(32), "caption button size");
        right = slot.left;
    });
    require(index == 3, "all three caption buttons placed");

    // 隐藏宿主始终未激活，关闭按钮仍使用标题栏前景。父窗被禁用时子控件本身可能没有 ODS_DISABLED。
    HWND owner = CreateWindowW(L"STATIC",nullptr,WS_POPUP,0,0,10,10,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
    require(owner != nullptr, "caption host");
    struct Owner { HWND window; ~Owner() { DestroyWindow(window); } } cleanup{owner};
    HWND close = CreateWindowW(L"BUTTON",L"关闭",WS_CHILD,0,0,10,10,owner,nullptr,GetModuleHandleW(nullptr),nullptr);
    require(close && GetActiveWindow() != owner, "inactive caption host");
    for (int height : {32, 31}) {
        const RECT slot{11, 7, 11 + fonts.px(46), 7 + fonts.px(height)};
        const int mx = (slot.left + slot.right - 1) / 2, my = (slot.top + slot.bottom - 1) / 2;
        const int arm = fonts.px(3), x1 = mx - arm, y1 = my - arm;
        const int x2 = slot.left + slot.right - 1 - x1, y2 = slot.top + slot.bottom - 1 - y1;
        for (int state : {0, ODS_HOTLIGHT, ODS_SELECTED, ODS_DISABLED | ODS_SELECTED}) {
            DRAWITEMSTRUCT item{};
            item.CtlID = SC_CLOSE;
            item.hwndItem = close;
            item.rcItem = slot;
            item.itemState = state & ~ODS_DISABLED;
            EnableWindow(owner, !(state & ODS_DISABLED));
            // 模态禁用与旧按压/悬停同时出现时，应回到与页面相同的普通前景色。
            const auto face = state == ODS_SELECTED ? RGB(196,43,28) : state == ODS_HOTLIGHT ? RGB(232,17,35) : tint;
            const auto stroke = face == tint ? pb::captionInk : white;
            {
                ControlPaintBuffer buffer(dc, slot);
                item.hDC = buffer.dc();
                fill(item.hDC, slot, tint);
                pb::paintCaptionButton(item, state == ODS_HOTLIGHT || (state & ODS_DISABLED), false, fonts, CLR_INVALID);
            }
            // 对照 100% 缩放系统标题栏的十像素字形，四个端点均为实色，邻边保留平滑过渡。
            if (dpi==96) {
                const int left=slot.left+(slot.right-slot.left-10)/2, top=slot.top+(slot.bottom-slot.top-10)/2;
                for (int y=0;y<10;++y) for (int x=0;x<10;++x) {
                    const int d=std::min(std::abs(x-y),std::abs(9-x-y));
                    const int expected=d==0 ? GetGValue(stroke) : d==1 ? (3*GetGValue(face)+GetGValue(stroke))/4 : GetGValue(face);
                    require(std::abs(GetGValue(GetPixel(dc,left+x,top+y))-expected)<=2,"close matches native stroke coverage");
                }
            }
            require(GetPixel(dc, mx, y1) == face && GetPixel(dc, x1, my) == face, "open spaces between close strokes");
            for (POINT p : {POINT{mx,my}, POINT{x1,y1}, POINT{x2,y1}, POINT{x1,y2}, POINT{x2,y2}}) {
                // 中心可能落在半像素处，在预期笔画位置左右各容许一个物理像素。
                int contrast = 0;
                for (int x = p.x - 1; x <= p.x + 1; ++x)
                    contrast = std::max(contrast, std::abs(GetGValue(GetPixel(dc, x, p.y)) - GetGValue(face)));
                if (3 * contrast < 2 * std::abs(GetGValue(stroke) - GetGValue(face))) {
                    std::fprintf(stderr, "close stroke at %d DPI, height %d, state %d, (%ld,%ld): contrast %d\n",
                                 dpi, height, state, p.x, p.y, contrast);
                    throw std::runtime_error("close stroke contrast");
                }
            }
        }
    }
}

// 在最小窗和宽窗检查位置、浏览器行、备份双入口及状态反馈，缩放后控件不可遮盖文字。
void checkSyncLayout(int dpi) {
    Fonts f;
    f.set(dpi);
    for (SIZE window : {SIZE{980,590}, SIZE{1160,742}, SIZE{1920,1080}}) {
        SyncView view;
        RECT area{f.px(233), f.px(48), f.px(window.cx - 26), f.px(window.cy - 12)};
        view.arrange(area,f);
        require(view.location.right < view.connect.left && view.connect.right < area.right &&
                view.vault.bottom < view.browserTitle.top, "vault location and WebDAV action");
        for (size_t i=0; i<view.rows.size(); ++i)
            require(view.pair[i].top > view.rows[i].top && view.pair[i].bottom < view.rows[i].bottom &&
                    view.pair[i].right == view.rows[i].right, "independent browser actions");
        require(view.browsers.bottom < view.backupTitle.top && view.backupTitle.bottom < view.backup.top &&
                view.backup.right < view.recovery.left && view.backup.bottom < view.feedback.top &&
                view.feedback.bottom-view.feedback.top >= f.px(20), "backup, recovery and result fit");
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
    setEditHint(edit,L"主密码或恢复密钥");
    fill(dc,field,white);
    send(edit,WM_PRINTCLIENT,reinterpret_cast<WPARAM>(dc),PRF_CLIENT);
    require(colorsIn(dc,field).size()>16,"native field cue coverage");
    // 安装真实表单，检查提示可被系统读取且不会成为提交值；键入与清空均保留同一提示。
    VaultWebDavPage dav;
    VaultCreatePage creation;
    dav.install(parent,f);
    creation.install(parent,f);
    for (auto [id,label] : {std::pair{1500,davAddressHint}, {1501,L"请输入用户名"}, {1502,L"请输入密码"},
                             {1503,L"请输入主密码或恢复密钥"}, {501,L"请设置主密码"}, {502,L"请再次输入主密码"}}) {
        auto input=GetDlgItem(parent,id);
        wchar_t cue[128]{};
        require(input && textOf(input).empty(),"form hint has no field value");
        SetWindowTextW(input,L"x");
        SetWindowTextW(input,L"");
        require(send(input,EM_GETCUEBANNER,reinterpret_cast<WPARAM>(cue),std::size(cue)) &&
                std::wstring_view(cue)==label && textOf(input).empty(),"native cue survives editing");
    }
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

// 首次进入的三个操作在同一行或同一列中等大排列；错误提示不能挤占窗口控制区。
void checkStartLayout(int dpi) {
    Fonts f;
    f.set(dpi);
    VaultStartView start;
    for (SIZE size : {SIZE{1160,742}, SIZE{980,590}, SIZE{631,460}, SIZE{480,320}}) {
        const RECT frame{0,0,f.px(size.cx),f.px(size.cy)};
        for (bool message : {false,true}) {
            start.arrange(frame,f,message);
            require(start.stacked == (size.cx < 650), "vault choices switch layout together");
            const auto first = start.cards.front(), last = start.cards.back();
            require(first.left >= f.px(24) && last.right <= frame.right-f.px(24) &&
                    std::abs(first.left+last.right-frame.right) <= 1, "center all three vault choices");
            for (size_t i=0; i<start.cards.size(); ++i) {
                RECT r = start.cards[i];
                require(std::abs((r.right-r.left)-(first.right-first.left))<=1 && r.bottom-r.top == first.bottom-first.top,
                        "equal vault action sizes");
                if (i) require(start.stacked ? r.left == first.left && r.top > start.cards[i-1].bottom :
                               r.top == first.top && r.left > start.cards[i-1].right, "vault actions do not overlap");
            }
            require(start.heading.top >= f.px(60) && start.heading.bottom < first.top &&
                    start.feedback.top > last.bottom && start.feedback.bottom <= frame.bottom, "status areas fit");
        }
    }
}

// 最近库与新选本地文件显示文件名，WebDAV 仍显示地址。输入框上方的标签与错误共用一行，避开 Hello 按钮。
void checkLandingLayout(int dpi) {
    Fonts f;
    f.set(dpi);
    pb::VaultLanding card;
    require(card.vaultName(LR"(C:\工作\资料.pbsync)", false) == L"资料" &&
            card.vaultName(L"资料.pbsync", false) == L"资料" &&
            card.vaultName(L"工作.去年.PBSYNC",false)==L"工作.去年" && card.vaultName(L".hidden",false)==L".hidden" &&
            card.vaultName(L"工作",false)==L"工作" && card.vaultName(L"https://example.test/vault/", true) == L"WebDAV 保险库", "local and remote identity");
    for (SIZE size : {SIZE{1160,742}, SIZE{980,590}, SIZE{631,460}, SIZE{480,360}}) {
        const RECT frame{0,0,f.px(size.cx),f.px(size.cy)};
        card.arrange(frame,f,true,f.px(200));
        const auto first = card.alternatives.front();
        require(card.heading.top >= f.px(64) && card.heading.left == card.panel.left &&
                card.heading.bottom < card.panel.top && card.panel.left == first.left &&
                card.panel.right == card.alternatives.back().right, "shared left-aligned content column");
        require(card.icon.right < card.name.left && card.name.bottom <= card.location.top &&
                card.location.bottom < card.divider.top && card.divider.bottom < card.hello.top &&
                card.credentialLabel.right < card.hello.left && card.hello.bottom < card.password.top,
                "location, credential label and biometric action stay separate");
        require(card.password.top == card.primary.top && card.password.bottom == card.primary.bottom &&
                card.password.right < card.primary.left && card.eye.right < card.password.right,
                "credential controls fit inside the panel");
        require(card.credentialLabel.bottom-card.credentialLabel.top >= f.px(35) &&
                card.panel.bottom-card.password.bottom==f.px(size.cy<420 ? 14 : 24) &&
                card.openFile.left>card.location.right && card.openFile.top==card.location.top &&
                card.openFile.right<=card.primary.right && card.openFile.right-card.openFile.left>=f.px(96) &&
                card.openFile.bottom-card.openFile.top>=f.px(24), "path action fits its icon, label and click target");
        card.arrange(frame,f,false,f.px(5000));
        require(card.openFile.right==card.primary.right && card.location.right<card.openFile.left &&
                card.credentialLabel.right==card.primary.right,"long paths yield space to open and feedback");
        require(first.top > card.panel.bottom && first.bottom < frame.bottom, "alternative actions fit");
        for (size_t i=1; i<card.alternatives.size(); ++i) {
            const auto r = card.alternatives[i];
            require(r.top == first.top && r.bottom == first.bottom && std::abs((r.right-r.left)-(first.right-first.left))<=1 &&
                    r.left > card.alternatives[i-1].right, "two equal unlock-page shortcuts");
        }
    }
}

// 新建、本次连接及已给定主密码的重连共享卡片布局。工作区受限时标签、输入和提交仍各有空间。
void checkVaultSetup(int dpi) {
    Fonts f;
    f.set(dpi);
    for (auto step : {SetupStep::local,SetupStep::server,SetupStep::remoteCreate,SetupStep::unlock}) {
        VaultSetupPanel panel(step);
        for (int height : {panel.height(), 320}) {
            RECT frame{0,0,f.px(height==320 ? 360 : panel.width()),f.px(height)};
            panel.arrange(frame,f);
            require(panel.heading.left==panel.card.left && panel.heading.bottom<panel.card.top &&
                    panel.cancel.right<panel.submit.left && panel.submit.bottom<panel.card.bottom, "actions inside setup card");
            for (int i=panel.firstField(); i<panel.fieldEnd(); ++i) {
                const auto& row = panel.fields[i];
                if (panel.isFile(i)) {
                    require(row.box.top>panel.card.top && row.box.bottom<panel.divider.top,"file identity above divider");
                    continue;
                }
                require(row.label.left > panel.card.left && row.label.right < panel.card.right &&
                        row.label.top > panel.card.top && row.label.bottom > row.label.top &&
                        row.box.top > row.label.bottom && row.box.bottom-row.box.top >= f.inputLineHeight &&
                        row.box.bottom < panel.submit.top,"setup label and input fit");
                if (i==panel.firstField()) continue;
                const auto previous = panel.fields[i-1];
                require(row.label.top>previous.box.bottom ||
                        (row.label.top==previous.label.top && row.box.left>previous.box.right),"separate setup fields");
            }
        }
    }
    // 新建主页面必须留出品牌区，错误紧跟对应输入框，长路径或重试不能挤走后续字段和按钮。
    VaultCreatePage page;
    auto& panel=page.panel;
    for (SIZE size : {SIZE{1160,742},SIZE{980,590},SIZE{520,700},SIZE{480,320}}) for (int field : {0,1,2}) {
        RECT frame{0,0,f.px(size.cx),f.px(size.cy)};
        panel.errorField=-1;
        panel.arrange(page.bounds(frame,f),f);
        const auto before=panel;
        panel.errorField=field;
        panel.arrange(page.bounds(frame,f),f);
        require(EqualRect(&before.card,&panel.card) && EqualRect(&before.divider,&panel.divider) &&
                EqualRect(&before.submit,&panel.submit) && EqualRect(&before.fields[1].box,&panel.fields[1].box) &&
                EqualRect(&before.fields[2].box,&panel.fields[2].box),"validation leaves form geometry unchanged");
        const bool stacked=panel.fields[1].box.top<panel.fields[2].box.top;
        require(stacked==(size.cx==520),"password fields reflow in narrow windows");
        require(panel.heading.top>=f.px(60) && panel.feedback.top>panel.fields[field].box.bottom &&
                panel.feedback.bottom<=(field==0 ? panel.divider.top : field==1 && stacked ? panel.fields[2].label.top : panel.submit.top) &&
                panel.feedback.bottom-panel.feedback.top>=f.px(20) && panel.submit.bottom<=frame.bottom,
                "inline create error fits below its own field");
    }
}

// 连续两帧只改变居中的圆弧。其余按钮内面保持绿色，即使静态文字也不能残留。
void checkUnlockSpinner(HDC dc, int dpi) {
    Fonts f;
    f.set(dpi);
    const RECT button{0,0,f.px(92),f.px(44)};
    std::vector<COLORREF> previous;
    pb::VaultLanding::paintBusyButton(dc,button,f,L"",0.f,true,white);
    for (int y=0; y<button.bottom; ++y) for (int x=0; x<button.right; ++x)
        previous.push_back(GetPixel(dc,x,y));
    pb::VaultLanding::paintBusyButton(dc,button,f,L"",120.f,true,white);
    int changes=0;
    RECT interior=button;
    InflateRect(&interior,-f.px(6),-f.px(6));
    for (int y=0; y<button.bottom; ++y) for (int x=0; x<button.right; ++x) {
        const auto before=previous[size_t(y*button.right+x)], after=GetPixel(dc,x,y);
        const bool central = std::abs(x-button.right/2)<=f.px(11) && std::abs(y-button.bottom/2)<=f.px(11);
        if (PtInRect(&interior,{x,y}) && !central)
            require(before==green && after==green,"unlock has no visible label");
        if (after!=before) {
            require(central,"spinner stays centered in button");
            ++changes;
        }
    }
    require(changes>8,"unlock spinner advances");
}
}

int wmain(int argc, wchar_t** argv) {
    try {
        WindowGraphicsRuntime graphics;
        require(graphics.ready(), "start GDI+");
        if (argc == 2 && std::wstring_view(argv[1]) == L"--browser-guide") {
            INITCOMMONCONTROLSEX controls{sizeof(controls), ICC_STANDARD_CLASSES};
            InitCommonControlsEx(&controls);
            pb::test::checkBrowserGuide();
            std::puts("Browser guides: installation, sync receipt, expiry and lock passed");
            return 0;
        }
        Surface surface;
        for (int dpi : {96, 120, 144, 192}) {
            checkServicePath(surface.dc(),dpi);
            checkControls(surface.dc(), dpi);
            checkCaptionButtons(surface.dc(), dpi);
            checkSyncLayout(dpi);
            checkFormText(surface.dc(), dpi);
            checkNavigation(dpi);
            checkStartLayout(dpi);
            checkLandingLayout(dpi);
            checkVaultSetup(dpi);
            checkUnlockSpinner(surface.dc(),dpi);
            checkLibraryLayout(dpi);
            std::printf("%d DPI passed\n", dpi);
        }
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
    return 0;
}
