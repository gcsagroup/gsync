#pragma once
// 原生下拉列表的选项尺寸和绘制，由 COMBOBOX 继续管理键盘、滚动、选中值和辅助功能。
#include "window_controls.hpp"

namespace pb::ui {
inline constexpr DWORD comboOptionsStyle = CBS_DROPDOWNLIST | CBS_OWNERDRAWFIXED | CBS_HASSTRINGS | WS_VSCROLL;

inline int comboOptionHeight(const Fonts& f) {
    return std::max(f.px(34), f.inputLineHeight + f.px(12));
}

// 仅接收 CBS_HASSTRINGS 控件的行。系统高对比度下使用用户选择的前景色和高亮色。
inline void paintComboOption(const DRAWITEMSTRUCT& item, const Fonts& f, int committed = CB_ERR) {
    if (item.itemID==UINT(-1) || (item.itemState & ODS_COMBOBOXEDIT)) return;
    const LRESULT length=send(item.hwndItem,CB_GETLBTEXTLEN,item.itemID);
    if (length==CB_ERR) return;
    std::wstring value(size_t(length)+1,L'\0');
    if (send(item.hwndItem,CB_GETLBTEXT,item.itemID,reinterpret_cast<LPARAM>(value.data()))==CB_ERR) return;
    value.resize(size_t(length));
    HIGHCONTRASTW contrast{sizeof(HIGHCONTRASTW),0,nullptr};
    const bool high=SystemParametersInfoW(SPI_GETHIGHCONTRAST,sizeof(contrast),&contrast,0) && (contrast.dwFlags & HCF_HIGHCONTRASTON);
    const bool selected=(item.itemState & ODS_SELECTED)!=0;
    // 原生列表在悬停时也会移动高亮。调用方可传入已确认的行，让对勾保留在实际值上。
    const bool checked = committed == CB_ERR ? selected : item.itemID == static_cast<UINT>(committed);
    const auto surface=high ? GetSysColor(COLOR_WINDOW) : white;
    const auto highlight=high ? GetSysColor(COLOR_HIGHLIGHT) : checked ? tint : soft;
    const auto tone=high ? GetSysColor(selected ? COLOR_HIGHLIGHTTEXT : COLOR_WINDOWTEXT) : checked ? greenDark : ink;
    RECT row=item.rcItem;
    fill(item.hDC,row,surface);
    InflateRect(&row,-f.px(3),-f.px(2));
    if (selected || (checked && !high)) roundBox(item.hDC,row,f.px(10),highlight,highlight);
    RECT valueBox=row;
    valueBox.left+=f.px(8); valueBox.right-=f.px(30);
    draw(item.hDC,value,valueBox,f.input,tone);
    if (checked) draw(item.hDC,L"\uE73E",{valueBox.right,row.top,row.right-f.px(5),row.bottom},f.icons,tone,DT_CENTER);
}
}
