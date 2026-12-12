#pragma once
// 密码详情的显示布局。操作按钮和绘制区域引用同一组 DPI 坐标，密码只在显式展开时转换为显示文本。
#include "library_view.hpp"
#include "vault.hpp"
#include <array>

namespace pb::ui {
struct PasswordDetailView {
    enum { copyTitle=190,copyWebsite,copyUsername,copyPassword,copyNotes,openWebsite };
    RECT emblem{}, title{}, edit{}, more{}, fields{}, eye{}, noteTitle{}, noteText{};
    std::array<RECT, 3> rows{};
    std::array<RECT,5> copies{};
    RECT website{};
    std::wstring websiteTarget; // 随当前选中项解析一次，锁定或换项时由宿主清除。
    bool hasPassword{}; // 只保留是否有值，详情遮罩期间无需缓存明文。

    void placeFields(const Entry& item,auto&& place) const {
        const std::array available{!item.title.empty(),!item.url.empty(),!item.username.empty(),hasPassword,!item.notes.empty()};
        for (size_t i=0;i<available.size();++i) if (available[i]) place(copyTitle+static_cast<int>(i),copies[i]);
        if (!websiteTarget.empty()) place(openWebsite,website);
    }

    void paintAction(const DRAWITEMSTRUCT& button,const Fonts& f,const Entry* selected,int copied) const {
        const auto id=static_cast<int>(button.CtlID);
        const auto r=button.rcItem;
        const auto dc=button.hDC;
        const bool inCard=id>=copyWebsite && id<=copyPassword;
        fill(dc,r,inCard || id==openWebsite ? white : paper);
        if (button.itemState&ODS_SELECTED) roundBox(dc,r,f.px(12),tint,tint);
        if (id==openWebsite && selected) {
            RECT value=r;
            value.right-=f.px(22);
            draw(dc,wide(selected->url),value,f.body,greenDark);
            draw(dc,L"\uE8A7",{value.right,r.top,r.right,r.bottom},f.icons,green,DT_CENTER);
        } else draw(dc,id==copied ? L"\uE73E" : L"\uE8C8",r,f.icons,id==copied ? green : secondary,DT_CENTER);
    }

    void arrange(int left, int right, int top, int bottom, const Fonts& f, bool trash) {
        auto px = [&](int n) { return f.px(n); };
        left += px(24);
        right -= px(24);
        top += px(24);
        emblem = {left, top, left + px(44), top + px(44)};
        more = {right - px(36), top + px(4), right, top + px(40)};
        edit = {more.left - px(84), more.top, more.left - px(8), more.bottom};
        copies[0]={edit.left-px(40),edit.top,edit.left-px(4),edit.bottom};
        title = {emblem.right + px(12), top, trash ? right : copies[0].left - px(4), emblem.bottom};
        fields = {left, emblem.bottom + px(22), right, emblem.bottom + px(22 + 3 * 52)};
        for (int i = 0; i < 3; ++i) {
            rows[i] = {left + px(16), fields.top + px(i * 52), right - px(16), fields.top + px((i + 1) * 52)};
            copies[i+1]={right-px(46),rows[i].top+px(8),right-px(10),rows[i].bottom-px(8)};
        }
        website={rows[0].left+px(80),rows[0].top+px(4),copies[1].left-px(4),rows[0].bottom-px(4)};
        const auto& password = rows.back();
        eye = {copies[3].left-px(40),password.top+px(8),copies[3].left-px(4),password.bottom-px(8)};
        noteTitle = {left + px(2), fields.bottom + px(20), right, fields.bottom + px(43)};
        noteText = {noteTitle.left, noteTitle.bottom + px(4), right, bottom - px(trash ? 72 : 18)};
        copies[4]={right-px(46),noteTitle.top-px(6),right-px(10),noteTitle.bottom+px(6)};
    }

    void paint(HDC dc, const Fonts& f, const Entry& item, bool revealed,bool trash) const {
        roundBox(dc, emblem, f.px(18), tint, tint);
        draw(dc, L"\uE72E", emblem, f.featureIcons, green, DT_CENTER);
        draw(dc, wide(item.title), title, f.brand, ink);
        roundBox(dc, fields, f.px(20), white, border);
        const LPCWSTR labels[]{L"网站", L"用户名", L"密码"};
        for (int i = 0; i < 3; ++i) {
            const RECT row = rows[i];
            if (i) fill(dc, {row.left, row.top, row.right, row.top + 1}, border);
            RECT value{row.left + f.px(80), row.top, trash ? row.right :
                (i==2 && item.kind=="login" ? eye.left : copies[i+1].left)-f.px(4), row.bottom};
            draw(dc, labels[i], {row.left, row.top, value.left - f.px(8), row.bottom}, f.small, secondary);
            if (!trash && i==0 && !websiteTarget.empty()) continue; // 可打开的网址由原生按钮绘制。
            if (i == 2 && hasPassword && !revealed) {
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
}
