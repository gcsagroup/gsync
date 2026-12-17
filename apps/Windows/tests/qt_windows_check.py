"""仅在临时配置中验收发布目录。使用系统 PATH 和包内 Qt 插件，避免误用开发机 SDK。"""
from pathlib import Path
import argparse
import ctypes
import os
import subprocess
import sys
import tempfile
import threading
import time
from ctypes import wintypes


def check_login_launch(program, title, server, env):
    """按实际登录参数启动临时发布包。客户端直接显示，服务端首帧隐藏且能被同一程序唤起。"""
    user = ctypes.windll.user32
    with subprocess.Popen([program, "--startup"], env=env, cwd=program.parent) as proc:
        try:
            deadline = time.monotonic() + 15
            hidden_since = None
            while time.monotonic() < deadline:
                if proc.poll() is not None:
                    raise RuntimeError(f"{program.name} 登录启动意外退出 {proc.returncode}")
                hwnd = user.FindWindowW(None, title)
                pid = wintypes.DWORD()
                if hwnd:
                    user.GetWindowThreadProcessId(hwnd, ctypes.byref(pid))
                if pid.value == proc.pid:
                    if user.IsWindowVisible(hwnd):
                        if server or user.IsIconic(hwnd):
                            raise RuntimeError("登录时主窗口显示状态不正确：" + program.name)
                        break
                    if server:
                        hidden_since = hidden_since or time.monotonic()
                        if time.monotonic() - hidden_since > .5:
                            break
                time.sleep(.02)
            else:
                raise RuntimeError("登录启动未创建预期窗口：" + program.name)
            if server:
                # 重复的登录启动不能抢焦点，只有用户手动打开才应唤起原窗口。
                subprocess.run([program, "--startup"], env=env, cwd=program.parent, timeout=10, check=True)
                if user.IsWindowVisible(hwnd):
                    raise RuntimeError("重复登录启动唤醒了服务窗口")
                subprocess.run([program], env=env, cwd=program.parent, timeout=10, check=True)
                if proc.poll() is not None or not user.IsWindowVisible(hwnd) or user.IsIconic(hwnd):
                    raise RuntimeError("手动打开没有唤起托盘服务")
            print(program.name, "login startup passed", flush=True)
        finally:
            proc.terminate()


def check(package, previews, runner, client_only):
    package = package.resolve()
    runner = runner.resolve()
    with tempfile.TemporaryDirectory(prefix="pbsync-fluent-") as tmp:
        env = {k: v for k, v in os.environ.items() if k not in
               {"QML_IMPORT_PATH", "QML2_IMPORT_PATH", "QT_PLUGIN_PATH", "QT_QPA_PLATFORM_PLUGIN_PATH"}}
        env.update(LOCALAPPDATA=tmp, APPDATA=tmp, PATH=os.pathsep.join((str(package), str(Path(os.environ["WINDIR"]) / "System32"))),
                   QML_IMPORT_PATH=str(package / "qml"), QT_PLUGIN_PATH=str(package), QT_QUICK_BACKEND="software",
                   QT_FORCE_STDERR_LOGGING="1")
        args = [runner]
        if previews:
            previews.mkdir(parents=True, exist_ok=True)
            args.append(previews.resolve())
        # 控件测试与发布程序分别启动。检查真实顶层窗口，缺 DLL 和 QML 加载失败均不能蒙混过关。
        # GUI 从真实入口请求模型列表和网页全文，仅访问本次进程绑定的回环测试站。
        sys.path.insert(0, str(Path(__file__).resolve().parents[3] / "Tests"))
        from bookmark_ai_fixture import Handler, ThreadingHTTPServer
        with ThreadingHTTPServer(("127.0.0.1", 0), Handler) as fixture:
            worker = threading.Thread(target=fixture.serve_forever, daemon=True)
            worker.start()
            try:
                env["PBSYNC_AI_TEST_URL"] = f"http://127.0.0.1:{fixture.server_port}"
                subprocess.run(args, cwd=package, env=env, check=True, timeout=180)
            finally:
                fixture.shutdown()
                worker.join()
                env.pop("PBSYNC_AI_TEST_URL")
        # 截图使用软件渲染保持像素稳定；两个正式程序按用户设备默认的图形后端冷启动。
        env.pop("QT_QUICK_BACKEND")
        # 仅更新客户端时保留现有托盘服务；全量构建仍验证两个发布程序。
        programs = [("Gsync.exe", "Gsync", "Client", "GsyncMainWindow")]
        if not client_only:
            programs.append(("Gsync-Server.exe", "Gsync 同步服务", "WebDAV", "GsyncWebDavWindow"))
        user = ctypes.windll.user32
        user.FindWindowW.argtypes = [wintypes.LPCWSTR, wintypes.LPCWSTR]
        user.FindWindowW.restype = wintypes.HWND
        user.GetWindowThreadProcessId.argtypes = [wintypes.HWND, ctypes.POINTER(wintypes.DWORD)]
        user.IsWindowVisible.argtypes = [wintypes.HWND]
        user.IsIconic.argtypes = [wintypes.HWND]
        user.ShowWindow.argtypes = [wintypes.HWND, ctypes.c_int]
        for executable, title, mutex, window_class in programs:
            kernel=ctypes.windll.kernel32
            kernel.OpenMutexW.restype = wintypes.HANDLE
            kernel.CloseHandle.argtypes = [wintypes.HANDLE]
            handle=kernel.OpenMutexW(0x100000,False,"Local\\GCSA.Gsync."+mutex+".Instance")
            if handle:
                kernel.CloseHandle(handle)
                raise RuntimeError("正式程序正在使用同一实例锁，无法在隔离桌面做冷启动验收：" + executable)
            proc=subprocess.Popen([package / executable],env=env,cwd=package)
            try:
                deadline=time.monotonic()+15
                while time.monotonic()<deadline:
                    hwnd=ctypes.windll.user32.FindWindowW(None,title)
                    pid=wintypes.DWORD()
                    if hwnd:
                        ctypes.windll.user32.GetWindowThreadProcessId(hwnd,ctypes.byref(pid))
                    if pid.value==proc.pid and ctypes.windll.user32.IsWindowVisible(hwnd):
                        break
                    if proc.poll() is not None:
                        raise RuntimeError(f"{executable} exited {proc.returncode}")
                    time.sleep(.05)
                else:
                    raise RuntimeError("未出现发布窗口：" + executable)
                # 隐藏的唤起接收窗必须属于刚启动的 Gsync。再次启动应还原本窗口并退出第二个进程。
                receiver = user.FindWindowW(window_class, None)
                owner = wintypes.DWORD()
                if receiver:
                    user.GetWindowThreadProcessId(receiver, ctypes.byref(owner))
                if owner.value != proc.pid:
                    raise RuntimeError("单实例接收窗口身份有误：" + executable)
                user.ShowWindow(hwnd, 6)  # SW_MINIMIZE
                subprocess.run([package / executable], env=env, cwd=package, timeout=10, check=True)
                deadline = time.monotonic() + 5
                while user.IsIconic(hwnd) and time.monotonic() < deadline:
                    time.sleep(.05)
                if proc.poll() is not None or user.IsIconic(hwnd) or not user.IsWindowVisible(hwnd):
                    raise RuntimeError("重复启动未还原已有 Gsync 窗口：" + executable)
                print(executable, "cold start and same-instance activation passed", flush=True)
            finally:
                proc.terminate()
                proc.wait(timeout=10)
            check_login_launch(package / executable, title, mutex == "WebDAV", env)


def isolated(package, previews, runner, client_only):
    """单独桌面可测试真实 Windows 平台插件，操作系统文件选择和鼠标不占用用户桌面。"""
    from webdav_clipboard_check import private_desktop
    with tempfile.TemporaryDirectory(prefix="pbsync-qt-results-") as tmp:
        log=Path(tmp)/"result.txt"
        with private_desktop(Path(sys.executable),shell_dialogs=True) as (launch,exited):
            args=[str(Path(__file__).resolve()),str(package.resolve()),"--runner",str(runner.resolve()),"--log",str(log)]
            if client_only:
                args.append("--client-only")
            if previews:
                args.extend(["--previews",str(previews.resolve())])
            proc=launch(*args)
            if ctypes.windll.kernel32.WaitForSingleObject(proc.process,200000)!=0:
                raise RuntimeError("Qt 窗口验收超时")
            print(log.read_text(encoding="utf-8",errors="replace") if log.exists() else "",flush=True)
            exited(proc,0)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("package", type=Path)
    parser.add_argument("--client-only", action="store_true", help="只验证客户端发布程序的冷启动，保留全部控件测试")
    parser.add_argument("--runner", type=Path)
    parser.add_argument("--previews", type=Path)
    parser.add_argument("--log", type=Path, help=argparse.SUPPRESS)
    args = parser.parse_args()
    runner = args.runner or args.package.resolve().parent / "cmake" / "QtWindowsCheck.exe"
    if args.log:
        with args.log.open("w",encoding="utf-8") as log:
            os.dup2(log.fileno(),1)
            os.dup2(log.fileno(),2)
            check(args.package,args.previews,runner,args.client_only)
    else:
        isolated(args.package,args.previews,runner,args.client_only)
