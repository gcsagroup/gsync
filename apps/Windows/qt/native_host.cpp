#include "native_host.hpp"
#include <wtsapi32.h>
#include <QGuiApplication>

// 消息窗不承载业务数据，也不接受跨进程传入的路径或口令。
int NativeHost::acquire(bool service, bool interactive) {
    const wchar_t *cls = service ? L"PBsyncWebDavWindow" : L"PBsyncMainWindow";
    auto result =
        lock_.enter(service ? L"Local\\GCSA.PBsync.WebDAV.Instance" : L"Local\\GCSA.PBsync.Client.Instance", cls,
                    interactive, [](HWND w) {
                        if (IsIconic(w))
                            ShowWindowAsync(w, SW_RESTORE);
                        return SetForegroundWindow(w) != FALSE;
                    });
    if (result != pb::LaunchResult::primary)
        return result == pb::LaunchResult::activated ? 0 : ERROR_ALREADY_EXISTS;
    WNDCLASSW wc{};
    wc.lpfnWndProc = dispatch;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = cls;
    if (!RegisterClassW(&wc))
        return 1;
    receiver_ =
        CreateWindowExW(WS_EX_TOOLWINDOW, cls, L"", WS_POPUP, 0, 0, 0, 0, nullptr, nullptr, wc.hInstance, this);
    if (!receiver_)
        return 1;
    WTSRegisterSessionNotification(receiver_, NOTIFY_FOR_THIS_SESSION);
    ChangeWindowMessageFilterEx(receiver_, pb::activateInstance, MSGFLT_ALLOW, nullptr);
    return -1;
}
NativeHost::~NativeHost() {
    if (receiver_) {
        WTSUnRegisterSessionNotification(receiver_);
        DestroyWindow(receiver_);
    }
}
void NativeHost::attach(QWindow *window) { window_ = window; }
void NativeHost::activate() {
    if (!window_)
        return;
    if (window_->windowState() == Qt::WindowMinimized)
        window_->showNormal();
    else
        window_->show();
    window_->raise();
    window_->requestActivate();
}
LRESULT CALLBACK NativeHost::dispatch(HWND w, UINT m, WPARAM a, LPARAM b) {
    if (m == WM_NCCREATE)
        SetWindowLongPtrW(w, GWLP_USERDATA,
                          reinterpret_cast<LONG_PTR>(reinterpret_cast<CREATESTRUCTW *>(b)->lpCreateParams));
    auto host = reinterpret_cast<NativeHost *>(GetWindowLongPtrW(w, GWLP_USERDATA));
    if (host) {
        if (m == pb::activateInstance && host->window_) {
            host->activate();
            return 1;
        }
        if (m == WM_APP + 2 && host->browserRequest) {
            host->browserRequest();
            return 0;
        }
        if ((m == WM_WTSSESSION_CHANGE && (a == WTS_SESSION_LOCK || a == WTS_SESSION_LOGOFF ||
                                           a == WTS_CONSOLE_DISCONNECT || a == WTS_REMOTE_DISCONNECT)) ||
            (m == WM_POWERBROADCAST && a == PBT_APMSUSPEND)) {
            if (host->locked)
                host->locked();
        }
    }
    return DefWindowProcW(w, m, a, b);
}
