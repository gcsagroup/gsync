#pragma once
// 只在当前 GUI 线程打开原生文件选择器时参与首次排版，不改变用户后续拖动和系统子弹窗的位置。
#include "dialog_window.hpp"
#include <commctrl.h>

// QFileDialog 与恢复密钥的系统保存窗口均由 Shell 创建 HWND，只接管指定宿主的第一个原生对话框。
class PickerPresentation {
    static constexpr ATOM dialogClass = 0x8002; // Windows 原生对话框类 #32770。
    inline static thread_local PickerPresentation *pending{};
    HWND owner_{};
    HWND picker_{};
    HHOOK hook_{};
    bool deferred_{};

    // 仅在当前选择器上占用本次调用的计时器编号，不复用 Shell 控件的固定编号。
    UINT_PTR idleTimer() const { return reinterpret_cast<UINT_PTR>(this); }
    void present() {
        if (!deferred_)
            return;
        deferred_ = false;
        const BOOL cloak = FALSE;
        if (FAILED(DwmSetWindowAttribute(picker_, DWMWA_CLOAK, &cloak, sizeof(cloak))) && IsWindow(picker_))
            PostMessageW(picker_, WM_CLOSE, 0, 0); // 合成器异常时取消选择，不能让看不见的模态框阻塞用户。
    }
    void stopWatching() {
        if (hook_) {
            UnhookWindowsHookEx(hook_);
            hook_ = nullptr;
            pending = nullptr;
        }
    }
    // 在系统提交坐标前处理首轮排版中的追加请求，不撤销已生效的移动，也不改变系统决定的大小或层级。
    void place(WINDOWPOS &pos) const {
        if (pos.flags & SWP_HIDEWINDOW)
            return;
        RECT current{};
        if (!GetWindowRect(picker_, &current))
            return;
        const bool sameSize = pos.flags & SWP_NOSIZE;
        POINT origin{};
        if (!dialogOrigin(owner_, sameSize ? current.right - current.left : pos.cx,
                           sameSize ? current.bottom - current.top : pos.cy, origin))
            return;
        if (origin.x == current.left && origin.y == current.top) {
            pos.flags |= SWP_NOMOVE;
        } else {
            pos.flags &= ~SWP_NOMOVE;
            pos.x = origin.x;
            pos.y = origin.y;
        }
    }
    void finish() {
        if (!picker_)
            return;
        KillTimer(picker_, idleTimer());
        RemoveWindowSubclass(picker_, pickerProc, 1);
        present();
        picker_ = nullptr;
    }
    static LRESULT CALLBACK pickerProc(HWND hwnd, UINT message, WPARAM w, LPARAM l, UINT_PTR, DWORD_PTR data) {
        auto &self = *reinterpret_cast<PickerPresentation *>(data);
        if (message == WM_TIMER && w == self.idleTimer()) {
            self.finish();
            return 0;
        }
        // 用户开始移动时立即交还控制。销毁时必须解除回调，不能留下指向本次模态调用的引用。
        if (message == WM_ENTERSIZEMOVE || message == WM_NCDESTROY)
            self.finish();
        const auto result = DefSubclassProc(hwnd, message, w, l);
        if (self.picker_ != hwnd)
            return result;
        if (message == WM_WINDOWPOSCHANGING) {
            self.place(*reinterpret_cast<WINDOWPOS *>(l));
        } else if (message == WM_WINDOWPOSCHANGED && (reinterpret_cast<const WINDOWPOS *>(l)->flags & SWP_SHOWWINDOW)) {
            // 同步绘制首帧后立即显示，不等待计时器或磁盘目录枚举。
            RedrawWindow(hwnd, nullptr, nullptr, RDW_UPDATENOW | RDW_ALLCHILDREN);
            self.present();
        }
        return result;
    }
    static LRESULT CALLBACK afterMessage(int code, WPARAM w, LPARAM l) {
        if (code == HC_ACTION && pending)
            pending->observe(*reinterpret_cast<const CWPRETSTRUCT *>(l));
        return CallNextHookEx(nullptr, code, w, l);
    }
    void observe(const CWPRETSTRUCT &msg) {
        if (msg.message != WM_SHOWWINDOW || !msg.wParam || GetWindow(msg.hwnd, GW_OWNER) != owner_ ||
            GetClassLongW(msg.hwnd, GCW_ATOM) != dialogClass || IsWindowVisible(msg.hwnd))
            return;
        stopWatching();
        centerBeforeShow(msg.hwnd, owner_);
        if (!SetWindowSubclass(msg.hwnd, pickerProc, 1, reinterpret_cast<DWORD_PTR>(this)))
            return;
        picker_ = msg.hwnd;
        // WM_TIMER 的优先级低于已排队的布局消息。只用它解除保护，普通 WM_NULL 或首个显示通知都可能过早。
        // 先确保有退出途径，再延后合成，避免安装失败留下不可见的模态框。
        if (!SetTimer(picker_, idleTimer(), USER_TIMER_MINIMUM, nullptr)) {
            finish();
            return;
        }
        const BOOL cloak = TRUE;
        deferred_ = SUCCEEDED(DwmSetWindowAttribute(picker_, DWMWA_CLOAK, &cloak, sizeof(cloak)));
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
        stopWatching();
        finish();
    }
    PickerPresentation(const PickerPresentation &) = delete;
    PickerPresentation &operator=(const PickerPresentation &) = delete;
};
