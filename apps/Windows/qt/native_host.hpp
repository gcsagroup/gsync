#pragma once
// Qt 窗口使用系统标题栏。独立的消息窗沿用原窗口类、单实例协议和 Windows 锁屏通知。
#include <QWindow>
#include <functional>
#include "single_instance.hpp"

class NativeHost {
  public:
    NativeHost() = default;
    ~NativeHost();
    int acquire(bool service, bool interactive);
    void attach(QWindow *window);
    HWND receiver() const { return receiver_; }
    std::function<void()> locked, browserRequest;
    void activate();

  private:
    static LRESULT CALLBACK dispatch(HWND, UINT, WPARAM, LPARAM);
    pb::InstanceLock lock_;
    HWND receiver_{};
    QWindow *window_{};
};
