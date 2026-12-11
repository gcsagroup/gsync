"""在交互桌面采样验收客户端的实际切页画面。仅使用临时最近位置，结束后关闭测试窗口。"""
import ctypes as c
from ctypes import wintypes as w
from contextlib import contextmanager
from pathlib import Path
import tempfile

from PIL import Image, ImageChops, ImageStat
from silent_sync_check import ROOT, control, rect, send, user
from vault_home_check import client, verify_landing, verify_unlock_hover


def pump_test_window():
    """处理同线程底板窗口的消息，避免跨进程所有者通知阻塞被测客户端的绘制。"""
    msg = w.MSG()
    while user.PeekMessageW(c.byref(msg), None, 0, 0, 1):
        user.TranslateMessage(c.byref(msg))
        user.DispatchMessageW(c.byref(msg))


@contextmanager
def visible_test_window(window, size=(980,600)):
    """把被测窗口置于本进程创建的底板上，避免跨进程置顶受前台权限限制；离开时恢复原所有者。"""
    work = w.RECT()
    assert user.SystemParametersInfoW(48,0,c.byref(work),0)
    width,height = min(size[0],work.right-work.left),min(size[1],work.bottom-work.top)
    x,y = (work.left+work.right-width)//2,(work.top+work.bottom-height)//2
    user.CreateWindowExW.restype = w.HWND
    user.SetWindowLongPtrW.argtypes, user.SetWindowLongPtrW.restype = [w.HWND,c.c_int,w.LPARAM],w.LPARAM
    base = user.CreateWindowExW(0x08000080,"STATIC","PB Sync UI Test",0x80000104,x-2,y-2,width+4,height+4,
                                None,None,None,None)
    assert base
    previous = user.SetWindowLongPtrW(window,-8,base)
    try:
        assert user.SetWindowPos(base,-1,x-2,y-2,width+4,height+4,0x50)
        assert user.SetWindowPos(window,-1,x,y,width,height,0x50)
        assert user.SetWindowPos(base,window,0,0,0,0,0x13)
        c.windll.dwmapi.DwmFlush()
        yield
    finally:
        user.SetWindowLongPtrW(window,-8,previous)
        user.DestroyWindow(w.HWND(base))


def read_frame(window, area, size=(220,120), *, popup=None):
    """只读取当前测试窗口的内容区；若有其他程序遮挡则终止，图像只在内存中比较。"""
    pump_test_window()
    left, top, right, bottom = area
    width, height = right-left, bottom-top
    x, y, r, b = rect(window)
    if not user.IsWindowVisible(window) or user.IsIconic(window) or not (x <= left < right <= r and y <= top < bottom <= b):
        raise RuntimeError("测试窗口已移动或收起，终止桌面采样")
    above = window
    while above := user.GetWindow(above, 3):  # GW_HWNDPREV
        if not user.IsWindowVisible(above) or user.GetWindow(above, 4) == window:
            continue
        # 原生下拉列表可能由组合框而非主窗口持有，只放行调用方取得的同一 UI 线程的弹层。
        if popup and user.GetWindowThreadProcessId(above, None) == user.GetWindowThreadProcessId(window, None):
            if above == popup:
                continue
            # SysShadow 没有所有者，须同时核对线程、类名和紧贴目标列表下方的 Z 序。
            if user.GetWindow(above, 3) == popup:
                kind = c.create_unicode_buffer(64)
                user.GetClassNameW(above, kind, len(kind))
                if kind.value == "SysShadow":
                    continue
        x, y, r, b = rect(above)
        cloaked = w.DWORD()
        c.windll.dwmapi.DwmGetWindowAttribute(w.HWND(above), 14, c.byref(cloaked), c.sizeof(cloaked))
        if not cloaked.value and max(x,left)<min(r,right) and max(y,top)<min(b,bottom):
            kind = c.create_unicode_buffer(64)
            user.GetClassNameW(above,kind,len(kind))
            raise RuntimeError(f"测试窗口被其他窗口遮挡 ({kind.value})")
    gdi = c.windll.gdi32
    screen = user.GetDC(None)
    dc = gdi.CreateCompatibleDC(screen)
    # 负高度的 32 位 DIB 与桌面坐标同向，只分配取样区域所需的像素。
    header = (c.c_uint32*10)(40,width,(-height)&0xffffffff,(32<<16)|1,0,0,0,0,0,0)
    bits = c.c_void_p()
    image = gdi.CreateDIBSection(screen,header,0,c.byref(bits),None,0)
    original = gdi.SelectObject(dc,image)
    try:
        assert original and gdi.BitBlt(dc,0,0,width,height,screen,left,top,0xcc0020)
        gdi.GdiFlush()
        frame = Image.frombytes("RGB",(width,height),c.string_at(bits,width*height*4),"raw","BGRX")
        return frame.resize(size,Image.Resampling.BOX) if size else frame
    finally:
        gdi.SelectObject(dc,original)
        gdi.DeleteObject(image)
        gdi.DeleteDC(dc)
        user.ReleaseDC(None,screen)


def check_route(window, area, enter, back):
    """比较每个屏幕样本与两个完整端点，允许光标闪烁，拒绝半页控件与另一页背景拼接。"""
    def distance(first, second):
        return sum(ImageStat.Stat(ImageChops.difference(first,second)).mean)/3

    def endpoint(action):
        send(window,0x0111,action,control(window,action))
        c.windll.dwmapi.DwmFlush()
        return read_frame(window,area)

    target, home = endpoint(enter), endpoint(back)
    difference = distance(home,target)
    assert difference>3, "两个目标页面未成功显示"
    worst = 0
    for action in (enter,back)*10:
        assert user.PostMessageW(window,0x0111,action,control(window,action))
        for _ in range(3):
            c.windll.dwmapi.DwmFlush()
            sample = read_frame(window,area)
            worst = max(worst,min(distance(home,sample),distance(target,sample)))
        send(window,0,0,0)
    assert worst < difference*.2, (enter,worst,difference)
    print(f"{enter}: 60 frames, maximum difference from complete page {worst:.3f}")


def check_pointer(window):
    """在空的解锁框边缘往返移动指针，检查提示文字在每一帧都可见；不点击也不读取密码。"""
    left,top,right,bottom = rect(control(window,131))
    y = (top+bottom)//2
    area = (left+5,top,min(left+160,right),bottom)
    initial = w.POINT()
    assert user.GetCursorPos(c.byref(initial))
    last = None
    try:
        baseline = read_frame(window,area)
        for x in (left-3,left+8,left+40,left+90,left+8,left-3)*3:
            if last is not None:
                now = w.POINT()
                user.GetCursorPos(c.byref(now))
                assert (now.x,now.y) == last, "鼠标已由用户接管"
            assert user.SetCursorPos(x,y)
            last = x,y
            c.windll.dwmapi.DwmFlush()
            frame = read_frame(window,area)
            assert max(ImageStat.Stat(ImageChops.difference(baseline,frame)).mean)<1.5, "移动鼠标时解锁提示发生闪变"
    finally:
        now = w.POINT()
        if user.GetCursorPos(c.byref(now)) and (now.x,now.y)==last:
            user.SetCursorPos(initial.x,initial.y)


def configure_capture():
    """为桌面合成帧采样声明 Win32 句柄宽度，供首页和工作区的交互验收复用。"""
    gdi = c.windll.gdi32
    user.GetWindow.argtypes, user.GetWindow.restype = [w.HWND,w.UINT],w.HWND
    user.SetWindowPos.argtypes = [w.HWND,w.HWND,c.c_int,c.c_int,c.c_int,c.c_int,w.UINT]
    gdi.CreateCompatibleDC.argtypes, gdi.CreateCompatibleDC.restype = [w.HDC],w.HDC
    gdi.CreateDIBSection.argtypes = [w.HDC,c.c_void_p,w.UINT,c.POINTER(c.c_void_p),w.HANDLE,w.DWORD]
    gdi.CreateDIBSection.restype = w.HBITMAP
    gdi.SelectObject.argtypes, gdi.SelectObject.restype = [w.HDC,w.HANDLE],w.HANDLE
    gdi.BitBlt.argtypes = [w.HDC,c.c_int,c.c_int,c.c_int,c.c_int,w.HDC,c.c_int,c.c_int,w.DWORD]
    gdi.DeleteObject.argtypes, gdi.DeleteDC.argtypes = [w.HANDLE],[w.HDC]


def check():
    """创建本次测试专属的客户端窗口，检查真实悬停消息及新建、连接两个往返路径。"""
    configure_capture()
    with tempfile.TemporaryDirectory(prefix="pbsync-page-") as tmp:
        root = Path(tmp)
        (root/"PBsync").mkdir()
        (root/"PBsync"/"last-location").write_text(str(root/"test.pbsync"),encoding="utf-8")
        with client(ROOT/"build/windows/WindowCheck.exe",root) as window:
            verify_landing(window,True)
            with visible_test_window(window):
                # 先提交测试窗口的尺寸和初次曝光，再统计悬停引发的重绘。
                assert user.RedrawWindow(window, None, None, 0x0181)
                c.windll.dwmapi.DwmFlush()
                verify_unlock_hover(window)
                check_pointer(window)
                left,top,right,bottom = rect(window)
                area = (left+28,top+70,right-28,bottom-32)
                for enter,back in ((130,721),(117,1721)):
                    check_route(window,area,enter,back)


if __name__ == "__main__":
    check()
