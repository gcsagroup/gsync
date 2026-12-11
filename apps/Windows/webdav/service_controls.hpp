#pragma once
// WebDAV 表单的原生控件外观。下拉列表、勾选状态、键盘导航和辅助功能继续由 Windows 管理。
#include "window_controls.hpp"
#include <cmath>

namespace pb::davhost {
inline constexpr COLORREF fieldSurface = RGB(248, 250, 249), fieldOutline = RGB(204, 218, 213);

// 路径中的拉丁字母和斜杠使用 Windows 界面字体，平滑方式跟随系统，中文由 GDI 字体链接补全。
struct ServiceFonts : ui::Fonts {
    HFONT path{};
    int pathLineHeight{};
    void set(int value) {
        ui::Fonts::set(value);
        if (path) DeleteObject(path);
        path=make(15,FW_MEDIUM,L"Segoe UI",DEFAULT_QUALITY);
        HDC dc=GetDC(nullptr);
        pathLineHeight=nativeLineHeight(dc,path);
        if (dc) ReleaseDC(nullptr,dc);
    }
    ~ServiceFonts() { if (path) DeleteObject(path); }
};

// 禁用的 EDIT 会强制使用系统灰字。只接管锁定路径的显示，编辑、选区、复制和键盘焦点仍由原生控件处理。
inline LRESULT CALLBACK pathEditProc(HWND edit,UINT message,WPARAM w,LPARAM l,UINT_PTR id,DWORD_PTR) {
    if (message==WM_NCDESTROY) RemoveWindowSubclass(edit,pathEditProc,id);
    if (!IsWindowEnabled(edit) && (message==WM_PAINT || message==WM_PRINTCLIENT || message==WM_ERASEBKGND)) {
        if (message==WM_ERASEBKGND) return 1;
        PAINTSTRUCT paint{};
        HDC dc=message==WM_PAINT ? BeginPaint(edit,&paint) : reinterpret_cast<HDC>(w);
        if (dc) {
            RECT client{},content{};
            GetClientRect(edit,&client);
            ui::send(edit,EM_GETRECT,0,reinterpret_cast<LPARAM>(&content));
            ui::ControlPaintBuffer buffer(dc,client);
            const auto target=buffer.dc();
            const int saved=SaveDC(target);
            const auto brush=reinterpret_cast<HBRUSH>(ui::send(GetParent(edit),WM_CTLCOLORSTATIC,
                reinterpret_cast<WPARAM>(target),reinterpret_cast<LPARAM>(edit)));
            FillRect(target,&client,brush);
            SelectObject(target,reinterpret_cast<HFONT>(ui::send(edit,WM_GETFONT)));
            SetBkMode(target,TRANSPARENT);
            const auto text=ui::textOf(edit);
            DrawTextW(target,text.c_str(),static_cast<int>(text.size()),&content,DT_LEFT|DT_SINGLELINE|DT_NOPREFIX|DT_END_ELLIPSIS);
            RestoreDC(target,saved);
        }
        if (message==WM_PAINT) EndPaint(edit,&paint);
        return 0;
    }
    return DefSubclassProc(edit,message,w,l);
}

inline void attachPathEdit(HWND edit) {
    if (!SetWindowSubclass(edit,pathEditProc,1,0)) throw Fault("无法初始化路径显示。");
}

// 目录操作共用圆头矢量笔画，随 DPI 缩放。
enum class DirectoryGlyph { add, cross, check };
inline void drawDirectoryAction(HDC dc,RECT bounds,const ui::Fonts& fonts,DirectoryGlyph glyph,COLORREF tone) {
    Gdiplus::Graphics graphics(dc);
    ui::shapes::configure(graphics);
    graphics.TranslateTransform((bounds.left+bounds.right)*.5f,(bounds.top+bounds.bottom)*.5f);
    graphics.ScaleTransform(fonts.dpi/96.f,fonts.dpi/96.f);
    Gdiplus::Pen pen(ui::shapes::color(tone),1.6f);
    pen.SetLineCap(Gdiplus::LineCapRound,Gdiplus::LineCapRound,Gdiplus::DashCapFlat);
    if (glyph==DirectoryGlyph::check) {
        pen.SetLineJoin(Gdiplus::LineJoinRound);
        const Gdiplus::PointF check[]{{-5.5f,0.f},{-1.5f,4.f},{6.f,-4.f}};
        graphics.DrawLines(&pen,check,3);
        return;
    }
    if (glyph==DirectoryGlyph::cross) graphics.RotateTransform(45.f);
    graphics.DrawLine(&pen,-6.f,0.f,6.f,0.f);
    graphics.DrawLine(&pen,0.f,-6.f,0.f,6.f);
}

// 启停是动作而非状态：使用实心播放三角和停止方块，按按钮的 DPI 绘制，避免依赖字体字形。
inline void drawServiceActionIcon(HDC dc, RECT slot, const ui::Fonts& fonts, bool stop, COLORREF tone) {
    const int size=fonts.px(10);
    const int left=slot.left+(slot.right-slot.left-size)/2, top=slot.top+(slot.bottom-slot.top-size)/2;
    if (stop) {
        ui::fill(dc,{left,top,left+size,top+size},tone);
        return;
    }
    const float x=static_cast<float>(left), y=static_cast<float>(top);
    Gdiplus::Graphics graphics(dc);
    ui::shapes::configure(graphics);
    Gdiplus::SolidBrush brush(ui::shapes::color(tone));
    const Gdiplus::PointF triangle[]{{x,y},{x+size,y+size*.5f},{x,y+size}};
    graphics.FillPolygon(&brush,triangle,3);
}

// 中心点持续可见，外圈在 2.4 秒内平滑扩张、变淡、收回。关闭动画时仅绘制中心点。
inline void drawRunningDot(HDC dc, RECT slot, const ui::Fonts& fonts, bool animate) {
    const LONG x = (slot.left + slot.right) / 2, y = (slot.top + slot.bottom) / 2;
    auto disk = [&](int radius, COLORREF color) {
        ui::roundBox(dc, {x-radius, y-radius, x+radius, y+radius}, 2*radius, color, color);
    };
    if (animate) {
        const double phase = (GetTickCount64() % 2400) / 2400.0;
        const double breath = (1 - std::cos(6.283185307179586 * phase)) / 2;
        const auto halo = RGB(135 + int(63*breath), 204 + int(24*breath), 183 + int(35*breath));
        disk(fonts.px(6) + int(std::lround(fonts.px(4)*breath)), halo);
    }
    disk(fonts.px(4), ui::green);
}

struct FieldColors { COLORREF surface, outline; };
// 外框与内容按同一状态取色，地址输出使用独立的静态底色。
inline FieldColors fieldColors(HWND field, bool readOnly) {
    if (readOnly) return {RGB(243, 247, 245), RGB(212, 224, 218)};
    if (!IsWindowEnabled(field)) return {RGB(237, 240, 239), RGB(217, 224, 221)};
    return {ui::white, RGB(139, 157, 148)};
}

// 控件重绘和原生列表展开时的选中值回调共用同一帧，避免系统先露出空的地址框。
inline void paintAddressValue(HWND combo, HDC target, const ui::Fonts& fonts) {
    RECT bounds{};
    GetClientRect(combo, &bounds);
    ui::ControlPaintBuffer buffer(target, bounds);
    HDC dc = buffer.dc();
    ui::fill(dc, bounds, fieldColors(combo, false).surface);
    const bool open = ui::send(combo, CB_GETDROPPEDSTATE) != FALSE;
    // 箭头以当前 DPI 的矢量线段绘制，窄尺寸下也保持对称；文字与同列编辑框对齐。
    const float cx = static_cast<float>(bounds.right-fonts.px(11)), cy = (bounds.bottom+bounds.top)*.5f;
    const float scale = fonts.dpi / 96.f, dy = (open ? -2.f : 2.f)*scale;
    {
        Gdiplus::Graphics graphics(dc);
        ui::shapes::configure(graphics);
        Gdiplus::Pen pen(ui::shapes::color(open ? ui::green : ui::secondary), 1.5f*scale);
        pen.SetLineJoin(Gdiplus::LineJoinRound);
        pen.SetLineCap(Gdiplus::LineCapRound, Gdiplus::LineCapRound, Gdiplus::DashCapFlat);
        const Gdiplus::PointF points[]{{cx-4*scale,cy-dy},{cx,cy+dy},{cx+4*scale,cy-dy}};
        graphics.DrawLines(&pen, points, 3);
    }
    bounds.left += fonts.px(5);
    bounds.right -= fonts.px(22);
    ui::draw(dc, ui::textOf(combo), bounds, fonts.input, IsWindowEnabled(combo) ? ui::ink : ui::secondary);
}

// 外框由父窗绘制；展开、选择和键盘导航仍交给原生 COMBOBOX。
inline LRESULT CALLBACK addressControlProc(HWND combo, UINT message, WPARAM w, LPARAM l, UINT_PTR, DWORD_PTR data) {
    if (message == WM_ERASEBKGND) return 1;
    if (message != WM_PAINT && message != WM_PRINTCLIENT) {
        const auto result=DefSubclassProc(combo,message,w,l);
        if (message==CB_SETCURSEL || message==CB_SHOWDROPDOWN || message==WM_SETFOCUS || message==WM_KILLFOCUS)
            InvalidateRect(combo,nullptr,FALSE);
        return result;
    }
    const auto& fonts = *reinterpret_cast<const ui::Fonts*>(data);
    PAINTSTRUCT paint{};
    HDC dc = message == WM_PAINT ? BeginPaint(combo, &paint) : reinterpret_cast<HDC>(w);
    paintAddressValue(combo, dc, fonts);
    if (message == WM_PAINT) EndPaint(combo, &paint);
    return 0;
}

// 只接管复选框绘制，点击文字或滑块、按空格、屏幕阅读器读取的仍是同一 HTTPS 选项。
inline void drawHttpsOption(const NMCUSTOMDRAW& item, const ui::Fonts& fonts) {
    RECT label = item.rc;
    const bool on = SendMessageW(item.hdr.hwndFrom, BM_GETCHECK, 0, 0) == BST_CHECKED;
    ui::fill(item.hdc, label, ui::white);
    ui::drawToggle(item.hdc, label, fonts, L"启用 HTTPS", on, !IsWindowEnabled(item.hdr.hwndFrom));
}
}
