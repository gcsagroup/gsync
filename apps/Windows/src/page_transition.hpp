#pragma once
// 原生控件换页时保留上一张完整画面，直到桌面合成器收到新页面。只在同步导航的作用域内使用。
#include "window_frame.hpp"

namespace pb::ui {
class PageTransition {
public:
    enum class Content { form, workspace };
private:
    HWND owner_, cover_{};
    static constexpr wchar_t activeFrame[] = L"PBsync.ActivePageTransition";
    static bool drawSnapshot(HWND owner, HDC memory, Content content) {
        // 表单含原生输入框，保留系统对密码遮罩、焦点和提示文字的完整绘制。
        if (content == Content::form)
            return PrintWindow(owner, memory, PW_CLIENTONLY | PW_RENDERFULLCONTENT) != FALSE;
        // 工作区列表逐行自绘。直接画到内存 DC，以免在覆盖层出现前触发可见列表的分次重绘。
        SendMessageW(owner, WM_PRINT, reinterpret_cast<WPARAM>(memory),
                     PRF_CLIENT | PRF_CHILDREN | PRF_ERASEBKGND);
        return true;
    }
public:
    explicit PageTransition(HWND owner, bool changing = true, Content content = Content::form) : owner_(owner) {
        DWORD affinity{};
        RECT area{};
        // 受保护的页面不创建副本。只向本进程的客户区请求绘制，不读取桌面或其他窗口。
        if (!changing || !IsWindowVisible(owner) || IsIconic(owner) ||
            !GetWindowDisplayAffinity(owner,&affinity) || affinity!=WDA_NONE ||
            !GetClientRect(owner,&area) || IsRectEmpty(&area)) return;
        HDC target=GetDC(owner);
        if (!target) return;
        HDC memory=CreateCompatibleDC(target);
        HBITMAP image=CreateCompatibleBitmap(target,area.right,area.bottom);
        HGDIOBJ original=memory && image ? SelectObject(memory,image) : nullptr;
        if (original && drawSnapshot(owner, memory, content)) {
            // 保留真实窗框和标题按钮。透明命中使这层短暂的显示内容不能接收输入。
            const int inset=MulDiv(8,GetDpiForWindow(owner),96);
            POINT source{inset,MulDiv(captionHeight,GetDpiForWindow(owner),96)}, position=source;
            SIZE size{area.right-2*inset,area.bottom-source.y-inset};
            ClientToScreen(owner,&position);
            if (size.cx>0 && size.cy>0) {
                cover_=CreateWindowExW(WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
                    L"STATIC",nullptr,WS_POPUP,position.x,position.y,size.cx,size.cy,owner,nullptr,GetModuleHandleW(nullptr),nullptr);
                if (cover_ && UpdateLayeredWindow(cover_,target,&position,&size,memory,&source,0,nullptr,ULW_OPAQUE) &&
                    GetWindowDisplayAffinity(owner,&affinity) && affinity==WDA_NONE && SetPropW(owner,activeFrame,cover_)) {
                    ShowWindow(cover_,SW_SHOWNOACTIVATE);
                    DwmFlush();
                }
            }
        }
        if (original) SelectObject(memory,original);
        if (image) DeleteObject(image);
        if (memory) DeleteDC(memory);
        ReleaseDC(owner,target);
    }
    PageTransition(const PageTransition&)=delete;
    PageTransition& operator=(const PageTransition&)=delete;
    // 会话锁定优先撤下上一页，不能让短暂的合成层遮住已锁定的界面。
    static void hideOnLock(HWND owner) {
        if (HWND cover=static_cast<HWND>(GetPropW(owner,activeFrame))) ShowWindow(cover,SW_HIDE);
    }
    // 提交真实输入控件后立即销毁合成层；失败或提前返回也不会留下窗口或位图。
    void finish() {
        if (!cover_) return;
        RedrawWindow(owner_,nullptr,nullptr,RDW_INVALIDATE | RDW_NOERASE | RDW_ALLCHILDREN | RDW_UPDATENOW);
        GdiFlush();
        DwmFlush();
        if (GetPropW(owner_,activeFrame)==cover_) RemovePropW(owner_,activeFrame);
        DestroyWindow(cover_);
        cover_=nullptr;
    }
    ~PageTransition() { finish(); }
};
}
