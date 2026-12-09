#pragma once
// 单行原生编辑框的空值提示。输入、选区、密码遮罩、输入法及辅助功能仍由 EDIT 管理。
#include "window_controls.hpp"

namespace pb::ui {
inline LRESULT CALLBACK editHintProc(HWND edit, UINT msg, WPARAM w, LPARAM l, UINT_PTR id, DWORD_PTR data) {
    if (msg == WM_NCDESTROY) RemoveWindowSubclass(edit, editHintProc, id);
    const auto hint = reinterpret_cast<LPCWSTR>(data);
    if ((msg == WM_PAINT || msg == WM_PRINTCLIENT) && (id == 1 || GetFocus() != edit) &&
        !GetWindowTextLengthW(edit) && hint && *hint) {
        PAINTSTRUCT paint{};
        HDC dc = msg == WM_PAINT ? BeginPaint(edit, &paint) : reinterpret_cast<HDC>(w);
        if (!dc) return 0;
        const int saved = SaveDC(dc);
        RECT client{}, content{};
        GetClientRect(edit, &client);
        SendMessageW(edit, EM_GETRECT, 0, reinterpret_cast<LPARAM>(&content));
        const bool readOnly = GetWindowLongPtrW(edit,GWL_STYLE) & ES_READONLY;
        const auto brush = reinterpret_cast<HBRUSH>(SendMessageW(GetParent(edit),
            readOnly ? WM_CTLCOLORSTATIC : WM_CTLCOLOREDIT, reinterpret_cast<WPARAM>(dc), reinterpret_cast<LPARAM>(edit)));
        HIGHCONTRASTW contrast{sizeof(contrast), 0, nullptr};
        const bool highContrast = SystemParametersInfoW(SPI_GETHIGHCONTRAST,sizeof(contrast),&contrast,0) &&
                                  (contrast.dwFlags & HCF_HIGHCONTRASTON);
        FillRect(dc, &client, brush && !highContrast ? brush : GetSysColorBrush(COLOR_WINDOW));
        const auto color = highContrast ? GetSysColor(COLOR_WINDOWTEXT) : RGB(77,96,89);
        draw(dc, hint, content, reinterpret_cast<HFONT>(SendMessageW(edit,WM_GETFONT,0,0)), color);
        RestoreDC(dc,saved);
        if (msg == WM_PAINT) EndPaint(edit, &paint);
        return 0;
    }
    const auto result = DefSubclassProc(edit,msg,w,l);
    // EDIT 会在焦点和键入消息里立即绘制。删除最后一个字符或重新聚焦时刷新空值提示。
    if ((msg == WM_SETFOCUS || msg == WM_KILLFOCUS || msg == WM_SETTEXT || msg == WM_CHAR ||
         msg == WM_CUT || msg == WM_CLEAR || msg == WM_UNDO || msg == EM_REPLACESEL) && !GetWindowTextLengthW(edit))
        InvalidateRect(edit,nullptr,FALSE);
    return result;
}

// hint 借用静态界面文案，不能传入用户数据。原生提示保留给辅助技术，绘制也支持经典主题。
inline void setEditHint(HWND edit, LPCWSTR hint, bool showFocused) {
    const UINT_PTR id = showFocused ? 1 : 2;
    RemoveWindowSubclass(edit,editHintProc,showFocused ? 2 : 1);
    SetWindowSubclass(edit,editHintProc,id,reinterpret_cast<DWORD_PTR>(hint));
    SendMessageW(edit, EM_SETCUEBANNER, showFocused, reinterpret_cast<LPARAM>(hint));
}
}
