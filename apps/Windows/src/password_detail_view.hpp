#pragma once
// 密码详情的显示布局。操作按钮和绘制区域引用同一组 DPI 坐标，密码只在显式展开时转换为显示文本。
#include "library_view.hpp"
#include "vault.hpp"
#include <array>

namespace pb::ui {
struct PasswordDetailView {
    RECT emblem{}, title{}, edit{}, more{}, fields{}, eye{}, noteTitle{}, noteText{};
    std::array<RECT, 3> rows{};

    void arrange(int left, int right, int top, int bottom, const Fonts& f, bool trash) {
        auto px = [&](int n) { return f.px(n); };
        left += px(24);
        right -= px(24);
        top += px(24);
        emblem = {left, top, left + px(44), top + px(44)};
        more = {right - px(36), top + px(4), right, top + px(40)};
        edit = {more.left - px(84), more.top, more.left - px(8), more.bottom};
        title = {emblem.right + px(12), top, trash ? right : edit.left - px(12), emblem.bottom};
        fields = {left, emblem.bottom + px(22), right, emblem.bottom + px(22 + 3 * 52)};
        for (int i = 0; i < 3; ++i) {
            rows[i] = {left + px(16), fields.top + px(i * 52), right - px(16), fields.top + px((i + 1) * 52)};
        }
        const auto& password = rows.back();
        eye = {right - px(47), password.top + px(7), right - px(9), password.bottom - px(7)};
        noteTitle = {left + px(2), fields.bottom + px(20), right, fields.bottom + px(43)};
        noteText = {noteTitle.left, noteTitle.bottom + px(4), right, bottom - px(trash ? 72 : 18)};
    }

    void paint(HDC dc, const Fonts& f, const Entry& item, bool revealed) const {
        roundBox(dc, emblem, f.px(18), tint, tint);
        draw(dc, L"\uE72E", emblem, f.featureIcons, green, DT_CENTER);
        draw(dc, wide(item.title), title, f.brand, ink);
        roundBox(dc, fields, f.px(20), white, border);
        const LPCWSTR labels[]{L"网站", L"用户名", L"密码"};
        for (int i = 0; i < 3; ++i) {
            const RECT row = rows[i];
            if (i) fill(dc, {row.left, row.top, row.right, row.top + 1}, border);
            RECT value{row.left + f.px(80), row.top, i == 2 && item.kind == "login" ? eye.left - f.px(8) : row.right, row.bottom};
            draw(dc, labels[i], {row.left, row.top, value.left - f.px(8), row.bottom}, f.small, secondary);
            if (i == 2 && item.kind == "login" && !revealed) {
                draw(dc, L"••••••••", value, f.bodyBold, ink);
                continue;
            }
            std::wstring text;
            if (i == 0) text = wide(item.url);
            else if (i == 1) text = wide(item.username);
            else if (revealed && item.kind == "login") text = wide(item.password);
            draw(dc, text.empty() ? L"—" : std::wstring_view(text), value, f.body, ink);
            if (i == 2) SecureZeroMemory(text.data(), text.size() * sizeof(wchar_t));
        }
        if (item.notes.empty()) return;
        draw(dc, L"备注", noteTitle, f.small, secondary);
        // 长备注在编辑或查看窗口可全文阅读。预览只解码有限长度，截断点退到完整 UTF-8 字符边界。
        size_t length = std::min<size_t>(item.notes.size(), 2048);
        while (length && length < item.notes.size() && (static_cast<unsigned char>(item.notes[length]) & 0xc0) == 0x80) --length;
        auto preview = wide(std::string_view(item.notes).substr(0, length));
        if (length < item.notes.size()) preview += L"…";
        drawTextBlock(dc, preview, noteText, f.body, ink, DT_WORDBREAK);
    }
};

// 显隐使用一对同尺寸的眼睛图标；斜线表示当前按钮执行隐藏操作。
inline void drawPasswordEye(HDC dc, RECT bounds, const Fonts& f, bool revealed, COLORREF tone) {
    Gdiplus::Graphics g(dc);
    shapes::configure(g);
    g.TranslateTransform((bounds.left + bounds.right) / 2.f, (bounds.top + bounds.bottom) / 2.f);
    g.ScaleTransform(f.dpi / 96.f, f.dpi / 96.f);
    Gdiplus::Pen pen(shapes::color(tone), 1.6f);
    Gdiplus::GraphicsPath eye;
    eye.AddBezier(-9.f, 0.f, -4.f, -8.f, 4.f, -8.f, 9.f, 0.f);
    eye.AddBezier(9.f, 0.f, 4.f, 8.f, -4.f, 8.f, -9.f, 0.f);
    eye.CloseFigure();
    g.DrawPath(&pen, &eye);
    g.DrawEllipse(&pen, -2.5f, -2.5f, 5.f, 5.f);
    if (revealed) g.DrawLine(&pen, -8.f, -8.f, 8.f, 8.f);
}
}
