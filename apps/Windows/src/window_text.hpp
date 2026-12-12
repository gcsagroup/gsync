#pragma once
// Windows 客户端与 WebDAV 窗体的文字排版。字号随窗口 DPI 转为物理像素，文字只在传入的 DC 上绘制。
#include "window_shapes.hpp"
#include <cmath>
#include <string_view>

namespace pb::ui {
// 每个顶层窗口持有自己的字体，供原生控件、尺寸测量和自绘文字共同使用。
struct Fonts {
    HFONT body{}, bodyBold{}, small{}, caption{}, section{}, title{}, brand{}, input{}, icons{}, featureIcons{}, captionSymbols{};
    int dpi = 96, inputLineHeight{};
    Fonts() = default;
    Fonts(const Fonts&) = delete;
    Fonts& operator=(const Fonts&) = delete;
    int px(int logical) const { return MulDiv(logical, dpi, 96); }
    void set(int value) {
        destroy();
        dpi = value;
        body = make(14, FW_NORMAL);
        bodyBold = make(14, FW_SEMIBOLD);
        small = make(14, FW_NORMAL);
        caption = make(13, FW_NORMAL);
        section = make(17, FW_SEMIBOLD);
        title = make(24, FW_SEMIBOLD);
        brand = make(18, FW_SEMIBOLD);
        // 编辑、树和下拉列表由 Windows 排版。选用适合小字号灰阶的系统字体，并按实际行高预留光标和选区。
        HDC dc = GetDC(nullptr);
        input = make(15, FW_NORMAL, inputFamily(dc));
        inputLineHeight = nativeLineHeight(dc,input);
        if (dc) ReleaseDC(nullptr, dc);
        icons = make(17, FW_NORMAL, L"Segoe MDL2 Assets");
        featureIcons = make(24, FW_NORMAL, L"Segoe MDL2 Assets");
        captionSymbols = make(10, FW_NORMAL, L"Segoe MDL2 Assets");
    }
    ~Fonts() { destroy(); }
private:
    // 字体随 Windows 版本和语言包而异。枚举确切家族，避免 GDI 静默替换为旧点阵字体。
    static LPCWSTR inputFamily(HDC dc) {
        for (auto family : {L"Noto Sans SC", L"DengXian"}) {
            LOGFONTW query{};
            query.lfCharSet = DEFAULT_CHARSET;
            lstrcpynW(query.lfFaceName, family, LF_FACESIZE);
            bool found = false;
            if (dc) EnumFontFamiliesExW(dc, &query, [](const LOGFONTW*, const TEXTMETRICW*, DWORD, LPARAM result) -> int {
                *reinterpret_cast<bool*>(result) = true;
                return 0;
            }, reinterpret_cast<LPARAM>(&found), 0);
            if (found) return family;
        }
        return L"Microsoft YaHei UI";
    }
protected:
    // 原生 EDIT 按字体的实际像素行高布局，切换显示器时重新测量。
    int nativeLineHeight(HDC dc,HFONT font) const {
        auto previous = dc ? SelectObject(dc,font) : nullptr;
        TEXTMETRICW metrics{};
        const int height=previous && GetTextMetricsW(dc,&metrics) ? metrics.tmHeight : px(24);
        if (previous) SelectObject(dc,previous);
        return height;
    }
    HFONT make(int size, int weight, LPCWSTR family = L"Microsoft YaHei UI", DWORD quality=ANTIALIASED_QUALITY) const {
        return CreateFontW(-px(size), 0, 0, 0, weight, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
            CLIP_DEFAULT_PRECIS, quality, DEFAULT_PITCH, family);
    }
private:
    void destroy() {
        for (auto font : {body, bodyBold, small, caption, section, title, brand, input, icons, featureIcons, captionSymbols}) if (font) DeleteObject(font);
    }
};

// 轮廓 API 可能把缺字当作成功绘制的方框。含缺字的整段交给 Windows 做字体回退和整形，
// 保留书签名中的表情、补充平面汉字等字符。逐段检查，不缓存保险库文本。
inline bool hasTextGlyphs(HDC dc, HFONT font, std::wstring_view text) {
    auto previous = SelectObject(dc, font);
    if (!previous) return false;
    bool supported = true;
    while (supported && !text.empty()) {
        WORD glyphs[128];
        const int count = static_cast<int>(std::min(text.size(), std::size(glyphs)));
        supported = GetGlyphIndicesW(dc, text.data(), count, glyphs, GGI_MARK_NONEXISTING_GLYPHS) != GDI_ERROR;
        for (int i = 0; supported && i < count; ++i) {
            const auto ch = text[i];
            if (IS_HIGH_SURROGATE(ch) || (ch >= L' ' && glyphs[i] == 0xffff))
                supported = false;
        }
        text.remove_prefix(count);
    }
    SelectObject(dc, previous);
    return supported;
}

// 使用当前 DPI 下的字体轮廓。测量与绘制共用字体、换行和省略规则。
class TextLayout {
    Gdiplus::Graphics graphics_;
    Gdiplus::Font font_;
    Gdiplus::StringFormat format_;
public:
    TextLayout(HDC dc, HFONT font, UINT flags) : graphics_(dc), font_(dc, font) {
        shapes::configure(graphics_);
        format_.SetFormatFlags(flags & DT_SINGLELINE ? Gdiplus::StringFormatFlagsNoWrap : 0);
        format_.SetTrimming(Gdiplus::StringTrimmingEllipsisCharacter);
        format_.SetAlignment(flags & DT_CENTER ? Gdiplus::StringAlignmentCenter :
                             flags & DT_RIGHT ? Gdiplus::StringAlignmentFar : Gdiplus::StringAlignmentNear);
        format_.SetLineAlignment(flags & DT_VCENTER ? Gdiplus::StringAlignmentCenter : Gdiplus::StringAlignmentNear);
    }

    bool paint(std::wstring_view text, RECT r, COLORREF color) {
        if (font_.GetLastStatus() != Gdiplus::Ok) return false;
        Gdiplus::FontFamily family;
        if (font_.GetFamily(&family) != Gdiplus::Ok) return false;
        Gdiplus::SolidBrush brush(shapes::color(color));
        const Gdiplus::RectF bounds(float(r.left), float(r.top), float(r.right-r.left), float(r.bottom-r.top));
        // 小字号 DrawString 仍会量化为 16 级。直接填充轮廓，深色按钮和浅色标签都有连续的笔画边缘。
        Gdiplus::GraphicsPath glyphs;
        graphics_.SetClip(bounds, Gdiplus::CombineModeIntersect);
        return glyphs.AddString(text.data(), static_cast<int>(text.size()), &family, font_.GetStyle(),
                font_.GetSize(), bounds, &format_) == Gdiplus::Ok && graphics_.FillPath(&brush, &glyphs) == Gdiplus::Ok;
    }

    SIZE measure(std::wstring_view text, int width) {
        Gdiplus::RectF measured;
        if (font_.GetLastStatus() != Gdiplus::Ok || graphics_.MeasureString(text.data(), static_cast<int>(text.size()),
                &font_, Gdiplus::RectF(0, 0, float(width), 0), &format_, &measured) != Gdiplus::Ok) return {};
        return {LONG(std::ceil(measured.Width)), LONG(std::ceil(measured.Height))};
    }
};

// 目标矩形使用 HDC 的逻辑坐标，兼容离屏缓冲、列表滚动和局部裁剪。字体转换失败时仍显示原生文字。
inline void drawTextBlock(HDC dc, std::wstring_view text, RECT r, HFONT font, COLORREF color, UINT flags) {
    if (text.empty() || IsRectEmpty(&r)) return;
    if (hasTextGlyphs(dc, font, text) && TextLayout(dc, font, flags).paint(text, r, color)) return;
    const int saved = SaveDC(dc);
    SelectObject(dc, font);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, color);
    DrawTextW(dc, text.data(), static_cast<int>(text.size()), &r, flags | DT_NOPREFIX | DT_END_ELLIPSIS);
    RestoreDC(dc, saved);
}

// 单行文字垂直居中。多行状态与说明由调用方选择换行区域和对齐方式。
inline void draw(HDC dc, std::wstring_view text, RECT r, HFONT font, COLORREF color, UINT alignment = DT_LEFT) {
    drawTextBlock(dc, text, r, font, color, alignment | DT_SINGLELINE | DT_VCENTER);
}

// 宽度为零表示单行自然宽度；回退时用同一个 HFONT 测量，避免标签和错误说明相互覆盖。
inline SIZE measureText(HDC dc, std::wstring_view text, int width, HFONT font) {
    const UINT flags = width > 0 ? DT_WORDBREAK : DT_SINGLELINE;
    if (text.empty()) return {};
    if (hasTextGlyphs(dc, font, text)) {
        auto size = TextLayout(dc, font, flags).measure(text, width);
        if (size.cy) return size;
    }
    auto old = SelectObject(dc, font);
    RECT r{0, 0, width, 0};
    DrawTextW(dc, text.data(), static_cast<int>(text.size()), &r, flags | DT_NOPREFIX | DT_CALCRECT);
    SelectObject(dc, old);
    return {r.right, r.bottom};
}
}
