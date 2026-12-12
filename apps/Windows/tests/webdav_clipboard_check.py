"""在一次性的 Windows 窗口站检查真实复制操作。窗口站拥有独立剪贴板，不读取或替换用户内容。"""
import argparse
from contextlib import contextmanager
import ctypes as c
from ctypes import wintypes as w
from pathlib import Path
import socket
import subprocess
import tempfile
import uuid

from webdav_window_check import ROOT, check_layout, click, control, read, send, user, wait, window, write


def clipboard_text():
    if not user.OpenClipboard(None):
        return ''
    kernel = c.windll.kernel32
    user.GetClipboardData.restype = w.HANDLE
    kernel.GlobalLock.argtypes, kernel.GlobalLock.restype = [w.HANDLE], c.c_void_p
    kernel.GlobalUnlock.argtypes = [w.HANDLE]
    try:
        handle = user.GetClipboardData(13)  # CF_UNICODETEXT
        address = kernel.GlobalLock(handle) if handle else None
        if not address:
            return ''
        try:
            return c.wstring_at(address)
        finally:
            kernel.GlobalUnlock(handle)
    finally:
        user.CloseClipboard()


def check_username_paste(hwnd):
    """仅在私有剪贴板验收。中文和中英混合内容整段拒绝，合法内容可粘贴、替换选区和撤销。"""
    source, edit = control(hwnd, 305), control(hwnd, 306)
    write(hwnd, 306, 'user99')
    send(edit, 0x00b1, 4, 6)
    for value in ('中文', 'abc中123', 'ａｂｃ', 'user_42'):
        write(hwnd, 305, value)
        send(source, 0x00b1, 0, -1)
        send(source, 0x0301, 0, 0)  # WM_COPY
        assert clipboard_text() == value
        if value == 'user_42':
            send(edit, 0x0302, 0, 0)
            assert read(hwnd, 306) == 'useruser_42'
            assert send(edit, 0x0304, 0, 0) and read(hwnd, 306) == 'user99'
        else:
            for message, key in ((0x0302, 0), (0x0102, 22)):
                send(edit, message, key, 0)
                assert read(hwnd, 306) == 'user99' and send(edit, 0x00b0, 0, 0) == (6 << 16) | 4
                assert read(hwnd, 312) == '请使用半角英文字符'


@contextmanager
def private_desktop(exe, *, shell_dialogs=False):
    """默认窗口站隔离剪贴板；测试系统文件选择器时可在交互窗口站另建桌面，仅用于文件操作。"""
    name = 'PBsyncClipboard' + uuid.uuid4().hex
    user.CreateWindowStationW.argtypes = [w.LPCWSTR, w.DWORD, w.DWORD, c.c_void_p]
    user.CreateWindowStationW.restype = w.HANDLE
    user.SetProcessWindowStation.argtypes = [w.HANDLE]
    user.CreateDesktopW.argtypes = [w.LPCWSTR, w.LPCWSTR, c.c_void_p, w.DWORD, w.DWORD, c.c_void_p]
    user.CreateDesktopW.restype = w.HANDLE
    user.SetThreadDesktop.argtypes = [w.HANDLE]
    if shell_dialogs:
        station_name, desktop_name = 'WinSta0', name
    else:
        station_name, desktop_name = name, 'Default'
        station = user.CreateWindowStationW(name, 0, 0x000f037f, None)
        assert station and user.SetProcessWindowStation(station)
    desktop = user.CreateDesktopW(desktop_name, None, None, 0, 0x000f01ff, None)
    assert desktop and user.SetThreadDesktop(desktop)
    class StartupInfo(c.Structure):
        _fields_ = [('cb', w.DWORD), ('reserved', w.LPWSTR), ('desktop', w.LPWSTR), ('title', w.LPWSTR),
                    ('window_settings', w.DWORD * 8), ('show', w.WORD), ('reserved_size', w.WORD),
                    ('reserved_data', c.c_void_p), ('stdio', w.HANDLE * 3)]

    class ProcessInfo(c.Structure):
        _fields_ = [('process', w.HANDLE), ('thread', w.HANDLE), ('pid', w.DWORD), ('tid', w.DWORD)]

    startup = StartupInfo()
    startup.cb, startup.desktop = c.sizeof(startup), station_name + '\\' + desktop_name
    kernel = c.windll.kernel32
    kernel.CreateProcessW.argtypes = [w.LPCWSTR, w.LPWSTR, c.c_void_p, c.c_void_p, w.BOOL, w.DWORD,
                                      c.c_void_p, w.LPCWSTR, c.POINTER(StartupInfo), c.POINTER(ProcessInfo)]
    kernel.WaitForSingleObject.argtypes = [w.HANDLE, w.DWORD]
    kernel.TerminateProcess.argtypes = [w.HANDLE, w.UINT]
    kernel.CloseHandle.argtypes = [w.HANDLE]
    kernel.GetExitCodeProcess.argtypes = [w.HANDLE, c.POINTER(w.DWORD)]
    children = []
    def launch(*args,program=exe):
        # 同一私有桌面上的测试辅助程序也由该上下文持有，仅回收本次创建的进程。
        info = ProcessInfo()
        path=str(program.resolve())
        command = c.create_unicode_buffer(subprocess.list2cmdline([path, *args]))
        assert kernel.CreateProcessW(path, command, None, None, False, 0, None, None,
                                     c.byref(startup), c.byref(info)), c.WinError()
        kernel.CloseHandle(info.thread)
        children.append(info)
        return info

    def exited(info, expected):
        assert kernel.WaitForSingleObject(info.process, 8000) == 0
        code = w.DWORD()
        assert kernel.GetExitCodeProcess(info.process, c.byref(code)) and code.value == expected, code.value

    try:
        yield launch, exited
    finally:
        for p in children:
            if kernel.WaitForSingleObject(p.process, 0) == 258:
                kernel.TerminateProcess(p.process, 1)
                kernel.WaitForSingleObject(p.process, 5000)
            kernel.CloseHandle(p.process)
    # 窗口站和桌面句柄随此专用进程退出关闭，均未切换到用户的输入桌面。


def check(exe, root):
    kernel = c.windll.kernel32
    with private_desktop(exe) as (launch, exited):
        # 冷启动竞争时即使首个窗口尚未建好也只能留下一个进程，崩溃后内核释放互斥量。
        cold = [launch() for _ in range(5)]
        def elected():
            living = [p for p in cold if kernel.WaitForSingleObject(p.process, 0) == 258]
            return living[0] if len(living) == 1 and window(living[0].pid, 'PBsyncWebDavWindow') else None
        owner = wait('冷启动唯一实例', elected)
        for p in cold:
            if p.pid != owner.pid:
                exited(p, 0)
        assert kernel.TerminateProcess(owner.process, 1)
        exited(owner, 1)
        proc = launch()
        hwnd = wait('重启隔离窗体', lambda: window(proc.pid, 'PBsyncWebDavWindow'))
        combo = wait('创建监听地址框', lambda: control(hwnd, 303))
        wait('初始启停按钮', lambda: read(hwnd, 313) == '启动服务')
        # 私有窗口站没有桌面外壳，显式显示首窗供布局和再次启动的验收使用。
        user.ShowWindow(hwnd, 5)
        check_layout(hwnd)
        check_username_paste(hwnd)
        loopback = send(combo, 0x146, 0, 0) - 1
        send(combo, 0x14e, loopback, 0)
        send(hwnd, 0x111, (1 << 16) | 303, combo)
        assert read(hwnd, 303) == '127.0.0.1'
        with socket.socket() as available:
            available.bind(('127.0.0.1', 0))
            port = available.getsockname()[1]
        write(hwnd, 304, str(port))
        write(hwnd, 305, str(root))
        write(hwnd, 306, 'clipboard-test')
        write(hwnd, 307, 'local-test-only')
        click(hwnd, 313)
        wait('启用复制', lambda: user.IsWindowEnabled(control(hwnd, 404)) and read(hwnd, 313) == '停止服务')
        # 私有窗口站没有 Explorer，直接隐藏窗口，验证再次启动仍能恢复同一服务。
        user.ShowWindow(hwnd, 0)
        assert not user.GetWindowLongW(hwnd, -16) & 0x10000000
        exited(launch(), 0)
        # 窗口站本身不可见，通过 WS_VISIBLE 验证进程确实恢复了窗口。
        assert user.GetWindowLongW(hwnd, -16) & 0x10000000 and read(hwnd, 306) == 'clipboard-test'
        exited(launch('--fixture'), 183)
        # 地址可拖选一部分并按原生选区复制；粘贴和键入均不能改变服务器计算的地址。
        address = f'http://127.0.0.1:{port}/dav/'
        output = control(hwnd, 310)
        assert user.IsWindowEnabled(output) and read(hwnd, 310) == address
        first, last = 7, 12
        start = send(output, 0x00d6, first, 0)
        end = send(output, 0x00d6, last, 0)
        send(output, 0x0201, 1, start)
        send(output, 0x0200, 1, end)
        send(output, 0x0202, 0, end)
        assert send(output, 0x00b0, 0, 0) == first | (last << 16)
        send(output, 0x0301, 0, 0)
        assert clipboard_text() == address[first:last]
        send(output, 0x0102, ord('X'), 0)
        send(output, 0x0302, 0, 0)
        assert read(hwnd, 310) == address
        # 窗口和托盘共用 WebDAV 连接地址，复制操作只触及当前测试窗口站。
        click(hwnd, 404)
        wait('复制连接地址', lambda: clipboard_text() == f'http://127.0.0.1:{port}/dav/')
        click(hwnd, 313)
        wait('同一按钮停服', lambda: read(hwnd, 313) == '启动服务' and read(hwnd, 309) == '已停止')
        assert not user.IsWindowEnabled(control(hwnd, 404))
        click(hwnd, 406)
        exited(proc, 0)
        reopened = launch()
        hwnd = wait('正常退出后重开', lambda: window(reopened.pid, 'PBsyncWebDavWindow'))
        wait('新实例就绪', lambda: control(hwnd, 406))
        click(hwnd, 406)
        exited(reopened, 0)
    print('Concurrent launch, crash/exit recovery, hidden-window activation, service toggle and unified vault clipboard URL passed.')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--exe', type=Path, default=ROOT / 'build/windows/PBsync-WebDAV.exe')
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as directory:
        check(args.exe, Path(directory))
