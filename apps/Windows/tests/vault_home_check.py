"""在隔离配置目录驱动真实 Win32 主窗口，验证最近位置、两类视图共用解锁和手动锁定。"""
import argparse
import ctypes
import os
from pathlib import Path
import subprocess
import tempfile
from silent_sync_check import command, control, find, send, set_text, user, wait


def check(exe, seed):
    if user.FindWindowW("PBsyncMainWindow", None):
        raise RuntimeError("此测试需要空闲的 PBsync 客户端会话")
    with tempfile.TemporaryDirectory(prefix="pbsync-home-") as tmp:
        root = Path(tmp)
        profile = root / "PBsync"
        profile.mkdir()
        subprocess.run([seed,root], check=True, timeout=30)
        vault = root / "中文保险库.pbsync"
        (profile / "last-location").write_text(str(vault),encoding="utf-8")
        app = subprocess.Popen([exe], env={**os.environ,"LOCALAPPDATA":tmp})
        try:
            window=wait("打开保险库首屏",lambda:find(app.pid,"PBsyncMainWindow"))
            visible=lambda i:user.IsWindowVisible(control(window,i))
            wait("最近位置可解锁",lambda:visible(131))
            assert all(visible(i) for i in (122,130,117))
            set_text(control(window,131),"测试口令")
            command(window,106)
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
            assert not visible(131)
            command(window,107)
            wait("手动锁定后可再次用最近位置解锁",lambda:visible(131) and not visible(115))
            assert (profile/"last-location").read_text(encoding="utf-8")==str(vault)
        finally:
            window=find(app.pid,"PBsyncMainWindow")
            if window: user.PostMessageW(window,0x0010,0,0)
            try: app.wait(4)
            except subprocess.TimeoutExpired: app.terminate(); app.wait(5)
    print("Windows home, recent vault, directory pagination, shared unlock and lock passed")


if __name__=="__main__":
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--exe",type=Path,default=Path("build/windows/PBsync.exe"))
    parser.add_argument("--seed",type=Path,default=Path("build/windows/UnifiedVaultCheck.exe"))
    args=parser.parse_args()
    check(args.exe.resolve(),args.seed.resolve())
