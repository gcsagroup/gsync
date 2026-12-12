"""检查真实窗口的桌面合成器圆角偏好，覆盖最大化、全屏和还原。"""
import ctypes as c
from ctypes import wintypes as w
import sys


def check_window_corners(hwnd, *, resize=False):
    """只调整本次启动的窗口；不支持原生圆角的旧系统也不能退回锯齿区域。"""
    user, gdi = c.windll.user32, c.windll.gdi32
    gdi.CreateRectRgn.restype = w.HANDLE
    gdi.DeleteObject.argtypes = [w.HANDLE]
    user.GetWindowRgn.argtypes = [w.HWND, w.HANDLE]
    region = gdi.CreateRectRgn(0, 0, 0, 0)
    assert region

    def check(rounded):
        assert not user.GetWindowRgn(hwnd, region), '窗口存在逐像素裁剪区域'
        if sys.getwindowsversion().build >= 22000:
            preference = c.c_int()
            hr = c.windll.dwmapi.DwmGetWindowAttribute(w.HWND(hwnd), 33, c.byref(preference), c.sizeof(preference))
            assert hr == 0 and preference.value == (2 if rounded else 1), (hr, preference.value, rounded)

    try:
        check(True)
        if resize:
            original = w.RECT()
            assert user.GetWindowRect(hwnd, c.byref(original))
            try:
                user.SendMessageW(hwnd, 0x0112, 0xf030, 0)  # SC_MAXIMIZE
                assert user.IsZoomed(hwnd)
                check(False)
                user.SendMessageW(hwnd, 0x0112, 0xf120, 0)  # SC_RESTORE
                check(True)
                class MonitorInfo(c.Structure):
                    _fields_ = [('size', w.DWORD), ('monitor', w.RECT), ('work', w.RECT), ('flags', w.DWORD)]
                info = MonitorInfo()
                info.size = c.sizeof(info)
                user.MonitorFromWindow.restype = w.HANDLE
                user.GetMonitorInfoW.argtypes = [w.HANDLE, c.c_void_p]
                assert user.GetMonitorInfoW(user.MonitorFromWindow(hwnd, 2), c.byref(info))
                r = info.monitor
                assert user.SetWindowPos(hwnd, None, r.left, r.top, r.right-r.left, r.bottom-r.top, 0x14)
                assert not user.IsZoomed(hwnd)
                check(False)
            finally:
                user.SetWindowPos(hwnd, None, original.left, original.top, original.right-original.left,
                                  original.bottom-original.top, 0x14)
            check(True)
    finally:
        gdi.DeleteObject(region)
