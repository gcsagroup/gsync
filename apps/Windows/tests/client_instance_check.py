"""驱动 Windows 生产客户端验证单实例。只操作本测试启动的窗口，保险库使用临时目录。"""
import argparse
import ctypes as c
from ctypes import wintypes as w
import os
from pathlib import Path
import shutil
import subprocess
import tempfile

from silent_sync_check import ROOT, command, control, find, send, set_text, user, wait

WINDOW = 'PBsyncMainWindow'
MUTEX = r'Local\GCSA.PBsync.Client.Instance'
kernel = c.windll.kernel32
kernel.CreateMutexW.argtypes = [c.c_void_p, w.BOOL, w.LPCWSTR]
kernel.CreateMutexW.restype = w.HANDLE
kernel.OpenMutexW.argtypes = [w.DWORD, w.BOOL, w.LPCWSTR]
kernel.OpenMutexW.restype = w.HANDLE
kernel.ReleaseMutex.argtypes = [w.HANDLE]
kernel.CloseHandle.argtypes = [w.HANDLE]
user.FindWindowW.argtypes = [w.LPCWSTR, w.LPCWSTR]
user.FindWindowW.restype = w.HWND
user.GetLastActivePopup.argtypes = [w.HWND]
user.GetLastActivePopup.restype = w.HWND


def check(exe, root, legacy):
    """覆盖并发冷启动、跨路径启动、最小化、模态输入、退出、崩溃接管，以及可选的旧版兼容。"""
    if user.FindWindowW(WINDOW, None):
        raise RuntimeError('当前桌面已有 PBsync 窗口，测试应在空闲桌面运行')
    env = dict(os.environ, LOCALAPPDATA=str(root))
    copied = root / 'PBsync-portable.exe'
    shutil.copyfile(exe, copied)
    processes = []

    def launch(path):
        proc = subprocess.Popen([path], env=env)
        processes.append(proc)
        return proc

    def close(proc, hwnd):
        assert user.PostMessageW(hwnd, 0x0010, 0, 0)
        assert proc.wait(8) == 0

    def check_restore(proc, hwnd):
        send(hwnd, 0x0112, 0xf020, 0)  # SC_MINIMIZE
        wait('原窗口最小化', lambda: user.IsIconic(hwnd))
        assert launch(copied).wait(8) == 0
        wait('重复启动还原原窗口', lambda: not user.IsIconic(hwnd) and find(proc.pid, WINDOW) == hwnd)

    try:
        # 原文件和改名副本同时冷启动，只允许一个进程进入主窗口，其余启动成功转交后退出。
        cold = [launch(path) for path in (exe, copied, exe, copied, exe)]

        def elected():
            living = [proc for proc in cold if proc.poll() is None]
            if len(living) == 1 and (hwnd := find(living[0].pid, WINDOW)):
                return living[0], hwnd
            return None

        owner, hwnd = wait('五个启动请求选出唯一实例', elected)
        assert all(proc is owner or proc.returncode == 0 for proc in cold)
        assert not user.IsWindowVisible(control(hwnd, 101)), "首屏不应显示密码库导航"
        check_restore(owner, hwnd)
        command(hwnd, 117)
        dialog = wait('打开首屏 WebDAV 连接表单', lambda: find(owner.pid, 'PBsyncForm'))
        title = c.create_unicode_buffer(64)
        user.GetWindowTextW(dialog, title, len(title))
        assert title.value == '连接 WebDAV'
        field = control(dialog, 500)
        draft = 'https://example.invalid/unfinished'
        set_text(field, draft)
        assert launch(exe).wait(8) == 0
        # 跨进程的 EDIT 用 WM_GETTEXT 回读合成草稿，GetWindowTextW 只适合读取对方的窗口标题。
        send(field, 0x000d, len(title), c.addressof(title))
        assert title.value == draft, '重复启动后表单草稿发生变化'
        assert user.GetLastActivePopup(hwnd) == dialog and not user.IsWindowEnabled(hwnd), '焦点应保留在原弹窗'
        command(dialog, 2)
        wait('关闭合成连接表单', lambda: not user.IsWindow(dialog))
        close(owner, hwnd)

        # 保留旁观句柄，让内核对象跨越强制退出；继任进程必须能接管遗弃的锁。
        owner = launch(exe)
        wait('正常退出后可重启', lambda: find(owner.pid, WINDOW))
        observer = kernel.OpenMutexW(0x00100000, False, MUTEX)  # SYNCHRONIZE
        assert observer
        try:
            owner.terminate()
            owner.wait(5)
            replacement = launch(copied)
            hwnd = wait('接管已退出进程的锁', lambda: find(replacement.pid, WINDOW))
            close(replacement, hwnd)
        finally:
            kernel.CloseHandle(observer)

        # 持锁者在约定时间内没有提供窗口时，重复启动应有界退出，不能以超时为由创建另一个客户端。
        stalled = kernel.CreateMutexW(None, True, MUTEX)
        assert stalled
        try:
            assert launch(exe).wait(9) == 183  # ERROR_ALREADY_EXISTS
            assert not user.FindWindowW(WINDOW, None)
        finally:
            kernel.ReleaseMutex(stalled)
            kernel.CloseHandle(stalled)

        if legacy:
            old = launch(legacy)
            hwnd = wait('启动无锁旧版', lambda: find(old.pid, WINDOW))
            check_restore(old, hwnd)
            close(old, hwnd)
    finally:
        for proc in processes:
            if proc.poll() is None:
                proc.terminate()
                proc.wait(5)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('exe', nargs='?', type=Path, default=ROOT / 'build/windows/PBsync.exe')
    parser.add_argument('--legacy', type=Path, help='支持旧主窗口类且尚未引入实例锁的客户端')
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as directory:
        check(args.exe.resolve(), Path(directory), args.legacy)
    print('PBsync single-instance checks passed')
