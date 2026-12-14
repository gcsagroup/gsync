#pragma once
// 只在当前 GUI 线程打开原生文件选择器时参与首次排版，不改变用户后续拖动和系统子弹窗的位置。
#include "dialog_window.hpp"

// QFileDialog 与恢复密钥的系统保存窗口均由 Shell 创建 HWND，只接管指定宿主的第一个原生对话框。
class PickerPresentation {
    static constexpr ATOM dialogClass = 0x8002; // Windows 原生对话框类 #32770。
    inline static thread_local PickerPresentation *pending{};
    HWND owner_{};
    HWND picker_{};
    HHOOK hook_{};
    bool deferred_{};

    void present() {
        if (!deferred_)
            return;
        deferred_ = false;
        const BOOL cloak = FALSE;
        if (FAILED(DwmSetWindowAttribute(picker_, DWMWA_CLOAK, &cloak, sizeof(cloak))) && IsWindow(picker_))
            PostMessageW(picker_, WM_CLOSE, 0, 0); // 合成器异常时取消选择，不能让看不见的模态框阻塞用户。
    }
    void detach() {
        if (hook_) {
            UnhookWindowsHookEx(hook_);
            hook_ = nullptr;
            pending = nullptr;
        }
    }
    static LRESULT CALLBACK afterMessage(int code, WPARAM w, LPARAM l) {
        if (code == HC_ACTION && pending)
            pending->observe(*reinterpret_cast<const CWPRETSTRUCT *>(l));
        return CallNextHookEx(nullptr, code, w, l);
    }
    void observe(const CWPRETSTRUCT &msg) {
        if (!picker_) {
            if (msg.message != WM_SHOWWINDOW || !msg.wParam || GetWindow(msg.hwnd, GW_OWNER) != owner_ ||
                GetClassLongW(msg.hwnd, GCW_ATOM) != dialogClass || IsWindowVisible(msg.hwnd))
                return;
            picker_ = msg.hwnd;
            centerBeforeShow(picker_, owner_);
            // 只延后选择器自身的合成。若系统没有派发预期的显示消息，下一轮消息也必须解除延后。
            const BOOL cloak = TRUE;
            deferred_ = PostMessageW(picker_, WM_NULL, 0, 0) &&
                        SUCCEEDED(DwmSetWindowAttribute(picker_, DWMWA_CLOAK, &cloak, sizeof(cloak)));
            return;
        }
        if (msg.hwnd != picker_)
            return;
        const bool shown = msg.message == WM_WINDOWPOSCHANGED &&
                           (reinterpret_cast<const WINDOWPOS *>(msg.lParam)->flags & SWP_SHOWWINDOW);
        if (!shown && msg.message != WM_NULL && msg.message != WM_NCDESTROY)
            return;
        detach();
        // 先解除监听再同步绘制，避免子控件处理绘制消息时递归进入。无需等待磁盘目录枚举完成。
        if (shown)
            RedrawWindow(picker_, nullptr, nullptr, RDW_UPDATENOW | RDW_ALLCHILDREN);
        present();
    }
  public:
    // 注册失败时沿用系统默认展示，仍由原生对话框处理用户的选择和取消。
    explicit PickerPresentation(HWND owner) : owner_(owner) {
        if (owner && !pending) {
            hook_ = SetWindowsHookExW(WH_CALLWNDPROCRET, afterMessage, nullptr, GetCurrentThreadId());
            if (hook_)
                pending = this;
        }
    }
    ~PickerPresentation() {
        detach();
        present();
    }
    PickerPresentation(const PickerPresentation &) = delete;
    PickerPresentation &operator=(const PickerPresentation &) = delete;
};
