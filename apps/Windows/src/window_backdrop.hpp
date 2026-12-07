#pragma once
// PBsync 和 WebDAV 使用同一整窗渐变；背景始终以宿主客户区为坐标系。
#include <windows.h>

namespace pb {
// 同一组颜色以整个客户区为坐标。系统 GDI 负责插值，经典或远程绘图失败时使用浅绿色底。
inline void paintWindowBackdrop(HDC dc, RECT frame) {
    if (IsRectEmpty(&frame)) return;
    auto vertex = [](LONG x, LONG y, COLORREF color) -> TRIVERTEX {
        return {x, y, static_cast<COLOR16>(GetRValue(color) * 257),
            static_cast<COLOR16>(GetGValue(color) * 257), static_cast<COLOR16>(GetBValue(color) * 257), 0};
    };
    TRIVERTEX vertices[]{
        vertex(frame.left, frame.top, RGB(245, 248, 239)),
        vertex(frame.right, frame.top, RGB(226, 241, 232)),
        vertex(frame.right, frame.bottom, RGB(193, 223, 209)),
        vertex(frame.left, frame.bottom, RGB(231, 241, 229)),
        vertex(frame.left + (frame.right-frame.left)/2, frame.top + (frame.bottom-frame.top)*2/5, RGB(246, 251, 245)),
    };
    GRADIENT_TRIANGLE faces[]{{0,1,4}, {1,2,4}, {2,3,4}, {3,0,4}};
    if (!GdiGradientFill(dc, vertices, 5, faces, 4, GRADIENT_FILL_TRIANGLE)) {
        SetDCBrushColor(dc, RGB(231, 241, 229));
        FillRect(dc, &frame, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
    }
}

// 原生子按钮拥有独立 DC，将窗口背景平移到按钮坐标后裁剪，悬停和重绘时底色也连续。
inline void paintBackdropUnder(HWND owner, const DRAWITEMSTRUCT& item, RECT frame) {
    POINT origin{};
    MapWindowPoints(item.hwndItem, owner, &origin, 1);
    OffsetRect(&frame, item.rcItem.left - origin.x, item.rcItem.top - origin.y);
    const int saved = SaveDC(item.hDC);
    IntersectClipRect(item.hDC, item.rcItem.left, item.rcItem.top, item.rcItem.right, item.rcItem.bottom);
    paintWindowBackdrop(item.hDC, frame);
    RestoreDC(item.hDC, saved);
}

}
