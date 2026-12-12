#pragma once
// 密码详情的显示布局。操作按钮和绘制区域引用同一组 DPI 坐标，密码只在显式展开时转换为显示文本。
#include "library_view.hpp"
#include "password_action_icon.hpp"
#include "vault.hpp"
#include <array>

namespace pb::ui {
struct PasswordDetailView {
    enum { copyWebsite=191,copyUsername,copyPassword,copyNotes,openWebsite };
    RECT emblem{}, title{}, edit{}, more{}, fields{}, eye{}, noteTitle{}, noteText{};
    std::array<RECT, 3> rows{};
    std::array<RECT,4> copies{};
    RECT website{};
    std::wstring websiteTarget; // 随当前选中项解析一次，锁定或换项时由宿主清除。
    bool hasPassword{}; // 只保留是否有值，详情遮罩期间无需缓存明文。

    void placeFields(const Entry& item,auto&& place) const {
        const std::array available{!item.url.empty(),!item.username.empty(),hasPassword,!item.notes.empty()};
        for (size_t i=0;i<available.size();++i) if (available[i]) place(copyWebsite+static_cast<int>(i),copies[i]);
        if (!websiteTarget.empty()) place(openWebsite,website);
    }

    void paintAction(const DRAWITEMSTRUCT& button,const Fonts& f,const Entry* selected,int copied) const {
        const auto id=static_cast<int>(button.CtlID);
        const auto r=button.rcItem;
        const auto dc=button.hDC;
        fill(dc,r,white);
        if (button.itemState&ODS_SELECTED) roundBox(dc,r,f.px(12),tint,tint);
        if (id==openWebsite && selected) {
            // 箭头紧跟地址。长网址给图标预留一格，文本和箭头共用同一点击区域。
            const auto url=wide(selected->url);
            const int end=std::min<LONG>(r.right-f.px(26),r.left+measureText(dc,url,0,f.body).cx+f.px(1));
            draw(dc,url,{r.left,r.top,end,r.bottom},f.body,greenDark);
            drawPasswordIcon(dc,{end+f.px(4),r.top,end+f.px(24),r.bottom},f,PasswordIcon::openLink,green);
        } else drawPasswordIcon(dc,r,f,id==copied ? PasswordIcon::done : PasswordIcon::copy,id==copied ? green : secondary);
    }

    void arrange(int left, int right, int top, int bottom, const Fonts& f, bool trash) {
        auto px = [&](int n) { return f.px(n); };
        left += px(28);
        right -= px(28);
        top += px(12);
        emblem = {left, top, left + px(52), top + px(52)};
        more = {right-px(36),top-px(4),right,top+px(32)};
        edit = {more.left - px(44), more.top, more.left - px(8), more.bottom};
        title = {emblem.right + px(14), top-px(3), trash ? right : edit.left-px(8), top+px(28)};
        rows[0]={title.left,more.bottom,right,more.bottom+px(36)};
        copies[0]={right-px(36),rows[0].top,right,rows[0].bottom};
        website={rows[0].left,rows[0].top,copies[0].left-px(6),rows[0].bottom};
        fields = {left,rows[0].bottom+px(20),right,rows[0].bottom+px(140)};
        for (int i=1;i<=2;++i) {
            rows[i]={left,fields.top+px((i-1)*60),right,fields.top+px(i*60)};
            copies[i]={right-px(36),rows[i].top+px(12),right,rows[i].bottom-px(12)};
        }
        const auto& password = rows.back();
        eye = {copies[2].left-px(40),password.top+px(12),copies[2].left-px(4),password.bottom-px(12)};
        noteTitle = {left,fields.bottom+px(16),right-px(48),fields.bottom+px(40)};
        noteText = {noteTitle.left, noteTitle.bottom + px(4), right-px(16), bottom - px(trash ? 80 : 28)};
        copies.back()={right-px(36),noteTitle.top-px(6),right,noteTitle.bottom+px(6)};
    }

    void paint(HDC dc, const Fonts& f, const Entry& item, bool revealed,bool trash) const {
        roundBox(dc, emblem, f.px(18), tint, tint);
        draw(dc, L"\uE72E", emblem, f.featureIcons, green, DT_CENTER);
        auto heading=title;
        if (item.url.empty()) heading.bottom=emblem.bottom;
        draw(dc,wide(item.title),heading,f.title,ink);
        // 网址跟随条目标题；可打开时由同一区域的原生按钮绘制和接收键盘、鼠标操作。
        if (trash || websiteTarget.empty()) draw(dc,wide(item.url),rows[0],f.body,secondary);
        for (int i=1;i<=2;++i) {
            const RECT row = rows[i];
            fill(dc, {row.left, row.top, row.right, row.top + 1}, border);
            RECT value{row.left + f.px(80), row.top, trash ? row.right :
                (i==2 && item.kind=="login" ? eye.left : copies[i].left)-f.px(4), row.bottom};
            draw(dc,i==1 ? L"用户名" : L"密码",{row.left,row.top,value.left-f.px(8),row.bottom},f.small,secondary);
            if (i == 2 && hasPassword && !revealed) {
                draw(dc, L"••••••••", value, f.bodyBold, ink);
                continue;
            }
            std::wstring text;
            if (i == 1) text = wide(item.username);
            else if (revealed && item.kind == "login") text = wide(item.password);
            draw(dc, text.empty() ? L"—" : std::wstring_view(text), value, f.body, ink);
            if (i == 2) SecureZeroMemory(text.data(), text.size() * sizeof(wchar_t));
        }
        if (item.notes.empty()) return;
        // 长备注在编辑或查看窗口可全文阅读。预览只解码有限长度，截断点退到完整 UTF-8 字符边界。
        size_t length = std::min<size_t>(item.notes.size(), 2048);
        while (length && length < item.notes.size() && (static_cast<unsigned char>(item.notes[length]) & 0xc0) == 0x80) --length;
        auto preview = wide(std::string_view(item.notes).substr(0, length));
        if (length < item.notes.size()) preview += L"…";
        fill(dc,{fields.left,fields.bottom,fields.right,fields.bottom+1},border);
        draw(dc, L"备注", noteTitle, f.small, secondary);
        drawTextBlock(dc, preview, noteText, f.body, ink, DT_WORDBREAK);
    }
};
}
