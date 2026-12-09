"""在隔离配置目录驱动真实 Win32 主窗口，验证最近位置、两类视图共用解锁和手动锁定。"""
import argparse
from contextlib import contextmanager
import ctypes
import os
from pathlib import Path
import subprocess
import tempfile
from silent_sync_check import command, control, find, rect, send, set_text, user, wait


@contextmanager
def client(exe, profile_root):
    """只操作使用临时配置启动的本次窗口，退出后才能重新模拟冷启动。"""
    app = subprocess.Popen([exe], env={**os.environ, "LOCALAPPDATA": str(profile_root)})
    try:
        yield wait("打开保险库首屏", lambda: find(app.pid, "PBsyncMainWindow"))
    finally:
        window = find(app.pid, "PBsyncMainWindow")
        if window:
            user.PostMessageW(window, 0x0010, 0, 0)
        try:
            app.wait(4)
        except subprocess.TimeoutExpired:
            app.terminate()
            app.wait(5)


def verify_landing(window, recent, screenshots=None):
    """检查首屏操作层级、工作区隔离以及主按钮在整个客户区中的水平位置。"""
    visible = lambda i: bool(user.IsWindowVisible(control(window, i)))
    wait("保险库入口就绪", lambda: visible(122) and visible(117) and visible(130))
    assert visible(131) == recent and visible(106) == recent
    assert not any(visible(i) for i in (100, 101, 102, 103, 104, 105, 107, 126))
    left, top, right, bottom = rect(control(window, 106 if recent else 122))
    win_left, _, win_right, _ = rect(window)
    assert abs(left + right - win_left - win_right) < 6, "主操作未在窗口居中"
    others = [rect(control(window, i)) for i in ((122, 130, 117) if recent else (130, 117))]
    assert all(y > bottom and end > start for start, y, end, _ in others)
    assert others[0][0] == left and others[-1][2] == right
    if screenshots:
        from PIL import ImageGrab
        screenshots.mkdir(parents=True, exist_ok=True)
        user.RedrawWindow(window, None, None, 0x0181)  # 同步绘制父窗口及原生子控件。
        ImageGrab.grab(window=window).save(screenshots / ("vault-recent.png" if recent else "vault-first.png"))


def check(exe, seed, screenshots):
    if user.FindWindowW("PBsyncMainWindow", None):
        raise RuntimeError("此测试需要空闲的 PBsync 客户端会话")
    with tempfile.TemporaryDirectory(prefix="pbsync-home-") as tmp:
        root = Path(tmp)
        profile = root / "PBsync"
        profile.mkdir()
        with client(exe, root) as window:
            verify_landing(window, False, screenshots)
            # 即使已排队的导航命令送达，锁定状态也不能显示资料库或配对控件。
            send(window, 0x0111, 102, control(window, 102))
            verify_landing(window, False)
        subprocess.run([seed, root], check=True, timeout=30)
        vault = root / "中文保险库.pbsync"
        (profile / "last-location").write_text(str(vault), encoding="utf-8")
        with client(exe, root) as window:
            visible = lambda i: user.IsWindowVisible(control(window, i))
            verify_landing(window, True, screenshots)
            # 错误口令清空输入并留在首屏，再经同一个输入框按 Enter 解锁。
            set_text(control(window, 131), "wrong-test-password")
            send(window, 0x0111, 106, control(window, 106))
            wait("错误口令后可重试", lambda: user.IsWindowEnabled(control(window, 131)))
            verify_landing(window, True)
            assert send(control(window, 131), 0x000e, 0, 0) == 0  # WM_GETTEXTLENGTH
            set_text(control(window, 131), "测试口令")
            assert user.PostMessageW(control(window, 131), 0x0100, 0x0d, 0)

            wait("已解锁收藏夹",lambda:visible(107) and visible(104))
            # 经实际目录和“显示更多”列表项续读，确认 64 条以后能到达最后一条。
            tree,items=control(window,104),control(window,105)
            def select(listing,control_id,index):
                assert send(listing,0x0186,index,0)>=0  # LB_SETCURSEL
                send(window,0x0111,control_id | (1<<16),listing)  # LBN_SELCHANGE
            name=ctypes.create_unicode_buffer("Paged folder")
            index=send(tree,0x01a2,-1,ctypes.addressof(name))  # LB_FINDSTRINGEXACT
            assert index>=0,"测试目录未显示"
            select(tree,104,index)
            wait("目录首段",lambda:send(items,0x018b,0,0)==65)
            select(items,105,64)
            wait("目录末段",lambda:send(items,0x018b,0,0)==103)
            command(window,101)
            wait("切换到同一保险库的账号",lambda:visible(107) and visible(115))
            assert all(visible(i) for i in (100, 101, 102)) and not visible(131)
            command(window,107)
            wait("手动锁定后可再次用最近位置解锁",lambda:visible(131) and not visible(115))
            assert (profile/"last-location").read_text(encoding="utf-8")==str(vault)
            verify_landing(window, True)
    print("Windows home, recent vault, directory pagination, shared unlock and lock passed")


if __name__=="__main__":
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--exe",type=Path,default=Path("build/windows/PBsync.exe"))
    parser.add_argument("--seed",type=Path,default=Path("build/windows/UnifiedVaultCheck.exe"))
    parser.add_argument("--screenshots", type=Path, help="保存使用合成数据的首次和最近位置首屏")
    args=parser.parse_args()
    check(args.exe.resolve(), args.seed.resolve(), args.screenshots)
