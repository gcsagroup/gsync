#pragma once
// Win32 自绘控件共用的矢量图形。调用方提供已铺好背景的 DC 和当前 DPI 下的物理像素坐标。
#include <windows.h>
#include <objidl.h>
#include <gdiplus.h>
#include <algorithm>

namespace pb::ui {
// 每个图形界面进程持有一份 GDI+ 会话，生命周期覆盖所有窗口和离屏绘制。
class WindowGraphicsRuntime {
    ULONG_PTR token_{};
public:
    WindowGraphicsRuntime() {
        Gdiplus::GdiplusStartupInput input;
        if (Gdiplus::GdiplusStartup(&token_, &input, nullptr) != Gdiplus::Ok) token_ = 0;
    }
    WindowGraphicsRuntime(const WindowGraphicsRuntime&) = delete;
    WindowGraphicsRuntime& operator=(const WindowGraphicsRuntime&) = delete;
    ~WindowGraphicsRuntime() { if (token_) Gdiplus::GdiplusShutdown(token_); }
    bool ready() const { return token_ != 0; }
};

namespace shapes {
inline Gdiplus::Color color(COLORREF value) {
    return Gdiplus::Color(GetRValue(value), GetGValue(value), GetBValue(value));
}

// 坐标与 Win32 RECT 一致，整数边界之间为一个像素。覆盖率仅混合曲线和斜线的边缘。
inline void configure(Gdiplus::Graphics& graphics) {
    graphics.SetPageUnit(Gdiplus::UnitPixel);
    graphics.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    graphics.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
}

inline void fillRounded(Gdiplus::Graphics& graphics, RECT r, int diameter, COLORREF face) {
    if (IsRectEmpty(&r)) return;
    const int width = r.right - r.left, height = r.bottom - r.top;
    const int d = std::clamp(diameter, 0, std::min(width, height));
    Gdiplus::SolidBrush brush(color(face));
    if (d == 0) {
        graphics.FillRectangle(&brush, int(r.left), int(r.top), width, height);
    } else if (d == width && d == height) {
        graphics.FillEllipse(&brush, int(r.left), int(r.top), width, height);
    } else {
        Gdiplus::GraphicsPath path;
        path.AddArc(r.left, r.top, d, d, 180, 90);
        path.AddArc(r.right - d, r.top, d, d, 270, 90);
        path.AddArc(r.right - d, r.bottom - d, d, d, 0, 90);
        path.AddArc(r.left, r.bottom - d, d, d, 90, 90);
        path.CloseFigure();
        graphics.FillPath(&brush, &path);
    }
}
}

// 圆角参数是弧的直径。不同色的描边占用框内一物理像素，四边和裁剪区外保留原有背景。
inline void roundBox(HDC dc, RECT r, int diameter, COLORREF face, COLORREF outline) {
    if (IsRectEmpty(&r)) return;
    Gdiplus::Graphics graphics(dc);
    shapes::configure(graphics);
    shapes::fillRounded(graphics, r, diameter, outline);
    if (face != outline) {
        InflateRect(&r, -1, -1);
        shapes::fillRounded(graphics, r, std::max(2, diameter) - 2, face);
    }
}

// “全部收藏”的两种状态共用抗锯齿叠层轮廓，选中时填实顶层。线宽随窗口 DPI 变化。
inline void drawCollectionIcon(HDC dc, RECT slot, int dpi, bool active, COLORREF tone) {
    const float scale = dpi / 96.0f;
    const float x = (slot.left + slot.right) * 0.5f;
    const float y = (slot.top + slot.bottom) * 0.5f - 3 * scale;
    const float half = 8 * scale, rise = 4 * scale;
    Gdiplus::Graphics graphics(dc);
    shapes::configure(graphics);
    Gdiplus::Pen pen(shapes::color(tone), scale);
    pen.SetLineJoin(Gdiplus::LineJoinRound);
    const Gdiplus::PointF diamond[]{{x, y-rise}, {x+half, y}, {x, y+rise}, {x-half, y}};
    if (active) {
        Gdiplus::SolidBrush brush(shapes::color(tone));
        graphics.FillPolygon(&brush, diamond, 4);
    }
    graphics.DrawPolygon(&pen, diamond, 4);
    for (float edge : {y + 3 * scale, y + 6 * scale}) {
        const Gdiplus::PointF layer[]{{x-half, edge}, {x, edge+rise}, {x+half, edge}};
        graphics.DrawLines(&pen, layer, 3);
    }
}
}
