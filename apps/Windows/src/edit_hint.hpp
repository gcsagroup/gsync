#pragma once
// 原生编辑框的空值提示。输入、选区、密码遮罩、输入法及辅助功能仍由 EDIT 管理。
#include "window_controls.hpp"
#include <uxtheme.h>

namespace pb::ui {
inline constexpr wchar_t davAddressHint[]=L"例如 https://example.com/dav/";
inline LRESULT CALLBACK editHintProc(HWND edit, UINT msg, WPARAM w, LPARAM l, UINT_PTR id, DWORD_PTR data) {
    if (msg == WM_NCDESTROY) RemoveWindowSubclass(edit, editHintProc, id);
    const auto hint = reinterpret_cast<LPCWSTR>(data);
    if ((msg == WM_PAINT || msg == WM_PRINTCLIENT || msg == WM_ERASEBKGND) &&
        !GetWindowTextLengthW(edit) && hint && *hint) {
        if (msg == WM_ERASEBKGND) return 1;
        PAINTSTRUCT paint{};
        HDC dc = msg == WM_PAINT ? BeginPaint(edit, &paint) : reinterpret_cast<HDC>(w);
        if (!dc) return 0;
        RECT client{}, content{};
        GetClientRect(edit, &client);
        SendMessageW(edit, EM_GETRECT, 0, reinterpret_cast<LPARAM>(&content));
        // 空值提示和底面一次提交，避免鼠标越过原生 EDIT 边界时出现短暂的空白。
        {
            ControlPaintBuffer buffer(dc,client);
            const auto target = buffer.dc();
            const int saved = SaveDC(target);
            const bool readOnly = GetWindowLongPtrW(edit,GWL_STYLE) & ES_READONLY;
            const auto brush = reinterpret_cast<HBRUSH>(SendMessageW(GetParent(edit),
                readOnly ? WM_CTLCOLORSTATIC : WM_CTLCOLOREDIT, reinterpret_cast<WPARAM>(target), reinterpret_cast<LPARAM>(edit)));
            HIGHCONTRASTW contrast{sizeof(contrast), 0, nullptr};
            const bool highContrast = SystemParametersInfoW(SPI_GETHIGHCONTRAST,sizeof(contrast),&contrast,0) &&
                                      (contrast.dwFlags & HCF_HIGHCONTRASTON);
            FillRect(target, &client, brush && !highContrast ? brush : GetSysColorBrush(COLOR_WINDOW));
            const auto color = highContrast ? GetSysColor(COLOR_WINDOWTEXT) : RGB(77,96,89);
            const auto font=reinterpret_cast<HFONT>(SendMessageW(edit,WM_GETFONT,0,0));
            // 多行框的提示跟随第一行的插入位置，和输入首字后的基线一致。
            const UINT align=(GetWindowLongPtrW(edit,GWL_STYLE)&ES_MULTILINE) ? DT_TOP : DT_VCENTER;
            drawTextBlock(target,hint,content,font,color,DT_LEFT|DT_SINGLELINE|align);
            RestoreDC(target,saved);
        }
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
inline void setEditHint(HWND edit, LPCWSTR hint) {
    constexpr UINT_PTR id = 1;
    DWORD_PTR current{};
    if (GetWindowSubclass(edit,editHintProc,id,&current) && reinterpret_cast<LPCWSTR>(current)==hint) return;
    // 边框由宿主绘制，关闭 EDIT 主题自己的悬停动画。光标、选区和输入仍由系统处理。
    SetWindowTheme(edit,L"",L"");
    SetWindowSubclass(edit,editHintProc,id,reinterpret_cast<DWORD_PTR>(hint));
    SendMessageW(edit, EM_SETCUEBANNER, TRUE, reinterpret_cast<LPARAM>(hint));
}
}
