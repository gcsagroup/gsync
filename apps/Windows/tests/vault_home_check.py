"""在隔离配置目录驱动真实 Win32 主窗口，验证最近位置、两类视图共用解锁和手动锁定。"""
import argparse
from contextlib import contextmanager
import ctypes
from ctypes import wintypes
import os
import msvcrt
from pathlib import Path
import subprocess
import sys
import tempfile
from silent_sync_check import command, control, find, rect, send, set_text, user, wait
from webdav_clipboard_check import clipboard_text, private_desktop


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
    if recent:
        # 两个原生输入框共享当前 DPI 的编辑字体，隐藏或重新显示后也须一致。
        edit_font = send(control(window, 131), 0x0031, 0, 0)  # WM_GETFONT
        assert edit_font and edit_font == send(control(window, 103), 0x0031, 0, 0)
    assert not any(visible(i) for i in (100, 101, 102, 103, 104, 105, 107, 126))
    left, top, right, bottom = rect(control(window, 106 if recent else 122))
    win_left, _, win_right, _ = rect(window)
    links=[rect(control(window,i)) for i in (130,117)]
    assert links[0][2]<links[1][0] and min(r[1] for r in links)>bottom
    assert abs(links[0][0]+links[1][2]-win_left-win_right)<6
    if recent:
        field,eye,browse=(rect(control(window,i)) for i in (131,138,122))
        assert field[2]<=eye[0]<eye[2]<left and top<=field[1]<field[3]<=bottom
        assert browse[3]<top and abs(browse[2]-right)<3
    else:
        assert not visible(138) and abs(left+right-win_left-win_right)<6
    if screenshots:
        from PIL import ImageGrab
        screenshots.mkdir(parents=True, exist_ok=True)
        user.RedrawWindow(window, None, None, 0x0181)  # 同步绘制父窗口及原生子控件。
        ImageGrab.grab(window=window).save(screenshots / ("vault-recent.png" if recent else "vault-first.png"))


def window_for(owner, name):
    """窗口必须属于本次启动的进程，避免驱动其他程序的文件选择器。"""
    pid = ctypes.c_ulong()
    user.GetWindowThreadProcessId(owner, ctypes.byref(pid))
    return wait(name, lambda: find(pid.value, name))


def choose_path(owner, button, path, before_save=None):
    command(owner, button)
    dialog = window_for(owner, "#32770")
    # 不同系统版本会把文件名框嵌套在 DirectUI 或 ComboBox 中；仅枚举当前对话框。
    def filename_edit():
        candidates = []
        @ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM)
        def collect(child, _):
            name = ctypes.create_unicode_buffer(48)
            user.GetClassNameW(child, name, len(name))
            if name.value == "Edit" and user.IsWindowVisible(child):
                candidates.append(child)
            return True
        user.EnumChildWindows(dialog, collect, 0)
        return next((child for child in candidates if user.GetDlgCtrlID(child) in (1001, 1152)),
                    candidates[0] if candidates else None)
    field = wait("文件名输入框", filename_edit)
    set_text(field, str(path))
    if before_save:
        before_save()
    if user.IsWindow(dialog):
        command(dialog, 1)
    wait("文件选择完成", lambda: not user.IsWindow(dialog))


def verify_creation(window, root):
    """验证新建页 TXT 的实际内容、取消和重试，以及用同一密钥重开原库。"""
    target = root / "新建恢复测试.pbsync"
    choose_path(window, 130, target)
    form = window_for(window, "PBsyncForm")
    set_text(control(form, 500), "creation-fixture")
    set_text(control(form, 501), "creation-fixture")
    command(form, 1)
    def recovery_form():
        current = user.GetLastActivePopup(window)
        return current if current != window and control(current, 500) and not control(current, 501) else None
    key_dialog = wait("保存恢复密钥", recovery_form)
    key = ctypes.create_unicode_buffer(128)
    try:
        assert send(control(key_dialog, 500), 0x000d, len(key), ctypes.addressof(key)) == 44
        assert window_text(control(key_dialog, 611)) == "复制"
        assert window_text(control(key_dialog, 612)) == "保存到文件"
        command(key_dialog, 612)
        picker = window_for(key_dialog, "#32770")
        command(picker, 2)
        wait("取消保存后返回密钥页", lambda: not user.IsWindow(picker) and user.IsWindowEnabled(key_dialog))
        assert window_text(control(key_dialog, 700)) == "恢复密钥"
        rejected = root / "不应覆盖.pbsync"
        choose_path(key_dialog, 612, rejected)
        # 部分系统选择器会主动补上 .txt；若按原名返回，客户端必须拒绝保险库扩展名。
        suffixed = rejected.with_suffix(".pbsync.txt")
        wait("导出不能覆盖保险库", lambda: ".txt" in window_text(control(key_dialog, 700)) or suffixed.exists())
        assert not rejected.exists()
        if suffixed.exists():
            assert suffixed.read_bytes() == key.value.encode("utf-8")
        exported = root / "恢复材料.txt"
        choose_path(key_dialog, 612, exported)
        wait("导出 UTF-8 文本", lambda: exported.exists() and "文件已保存" in window_text(control(key_dialog, 700)))
        assert exported.read_bytes() == key.value.encode("utf-8"), "导出的内容与原密钥不符"
        command(key_dialog, 1)
        wait("确认后可锁定", lambda: user.IsWindowEnabled(window) and user.IsWindowVisible(control(window, 107)))
        command(window, 107)
        wait("回到解锁页", lambda: user.IsWindowVisible(control(window, 131)))
        choose_path(window, 122, target)
        wait("所选保险库使用内联凭据", lambda: user.IsWindowVisible(control(window, 131)) and user.IsWindowEnabled(window))
        assert not control(window, 135), "主密码和恢复密钥应共用输入框"
        assert send(control(window, 131), 0x000c, 0, ctypes.addressof(key))
        command(window, 106)
        wait("展示的恢复密钥能解锁", lambda: user.IsWindowVisible(control(window, 107)) and user.IsWindowEnabled(window))
        command(window, 102)
        wait("连接页的补存入口", lambda: user.IsWindowVisible(control(window, 136)))
        for password, expected in (("incorrect", "操作提示"), ("creation-fixture", "保存恢复密钥")):
            command(window, 136)
            verify = window_for(window, "PBsyncForm")
            set_text(control(verify, 500), password)
            command(verify, 1)
            wait("主密码确认窗已关闭", lambda: not user.IsWindow(verify))
            result = window_for(window, "PBsyncForm")
            assert window_text(result) == expected
            if password == "incorrect":
                assert not control(result, 500), "错误主密码后展示了密钥"
                command(result, 1)
            else:
                assert window_text(control(result, 500)) == key.value, "补存时密钥发生变化"
                assert user.IsWindowVisible(control(result, 611)) and user.IsWindowVisible(control(result, 612))
                # 系统选择器仍在派发消息时锁定保险库，选址返回也不能再写出原密钥。
                expired = root / "锁定后禁止导出.txt"
                choose_path(result, 612, expired, lambda: send(window, 0x02b1, 7, 0))
                wait("锁定后关闭恢复密钥窗口", lambda: not user.IsWindow(result))
                assert not expired.exists() and user.IsWindowVisible(control(window, 131))
            wait("宿主恢复可用", lambda: user.IsWindowEnabled(window))
    finally:
        ctypes.memset(key, 0, ctypes.sizeof(key))


def window_text(hwnd):
    value = ctypes.create_unicode_buffer(80)
    send(hwnd, 0x000d, len(value), ctypes.addressof(value))
    return value.value


def verify_private_copy(exe, seed):
    """在独立窗口站实点复制，检查剪贴板占用、完整文本和敏感标记，全程使用临时保险库。"""
    with tempfile.TemporaryDirectory(prefix="pbsync-copy-") as tmp:
        root = Path(tmp)
        profile = root / "PBsync"
        profile.mkdir()
        subprocess.run([seed, root], check=True, timeout=30)
        (profile / "last-location").write_text(str(root / "中文保险库.pbsync"), encoding="utf-8")
        os.environ["LOCALAPPDATA"] = tmp
        with private_desktop(exe) as (launch, exited):
            proc = launch()
            window = wait("隔离客户端", lambda: find(proc.pid, "PBsyncMainWindow"))
            # 私有窗口站没有桌面外壳，需要显式显示并为窗口分配工作区。
            user.ShowWindow(window, 5)
            user.MoveWindow(window, 0, 0, 1160, 742, True)
            def shown(i):
                return bool(user.GetWindowLongW(control(window, i), -16) & 0x10000000)
            wait("隔离配置中的最近保险库", lambda: shown(131))
            set_text(control(window, 131), "测试口令")
            assert send(control(window, 131), 0x000e, 0, 0) == len("测试口令")
            command(window, 106)
            wait("已解锁", lambda: shown(107))
            command(window, 102)
            wait("连接页", lambda: shown(136))
            command(window, 136)
            form = window_for(window, "PBsyncForm")
            set_text(control(form, 500), "测试口令")
            command(form, 1)
            key_form = wait("密钥操作", lambda: (d if (d := find(proc.pid, "PBsyncForm")) and control(d, 611) else None))
            assert user.OpenClipboard(None)
            try:
                command(key_form, 611)
                wait("剪贴板占用可重试", lambda: "复制失败" in window_text(control(key_form, 700)))
            finally:
                user.CloseClipboard()
            command(key_form, 611)
            wait("复制成功", lambda: "已复制" in window_text(control(key_form, 700)))
            assert clipboard_text() == window_text(control(key_form, 500))
            assert user.IsClipboardFormatAvailable(user.RegisterClipboardFormatW("ExcludeClipboardContentFromMonitorProcessing"))
            command(key_form, 1)
            wait("返回应用", lambda: user.IsWindowEnabled(window))
            user.PostMessageW(window, 0x0010, 0, 0)
            exited(proc, 0)


def submit_and_check_progress(window, vault, screenshots):
    """暂持合成 SQLite 文件的读锁区间，观察真正的等待帧，不给产品增加延时。"""
    with vault.open("r+b") as file:
        file.seek(0x40000000)
        msvcrt.locking(file.fileno(), msvcrt.LK_NBLCK, 512)
        try:
            primary = rect(control(window, 106))
            field = control(window, 131)
            # 按实际输入顺序聚焦再按 Enter。WM_SETTEXT 本身不会把键盘焦点交给输入框。
            send(field, 0x0201, 1, 0x00080008)
            send(field, 0x0202, 0, 0x00080008)
            set_text(field, "测试口令")
            assert user.PostMessageW(field, 0x0100, 0x0d, 0)
            busy = control(window, 134)
            wait("解锁进度可见", lambda: user.IsWindowVisible(busy))
            assert window_text(busy) == "正在解锁保险库"
            assert not any(user.IsWindowVisible(control(window,i)) for i in (100,101,102,106,117,122,130,131,138))
            progress=rect(busy)
            assert progress[0]<primary[0] and progress[2]==primary[2]
            if screenshots:
                from PIL import ImageGrab
                user.RedrawWindow(window, None, None, 0x0181)
                ImageGrab.grab(window=window).save(screenshots / "vault-unlocking.png")
        finally:
            file.seek(0x40000000)
            msvcrt.locking(file.fileno(), msvcrt.LK_UNLCK, 512)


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
            verify_creation(window, root)
        subprocess.run([seed, root], check=True, timeout=30)
        # 用实际长路径打开同一合成库，验证展示省略后仍能读写原文件。
        nested = root / "个人资料" / "项目归档" / "用于验证中间省略的长目录名称" / "收藏夹与密码"
        nested.mkdir(parents=True)
        vault = (root / "中文保险库.pbsync").rename(nested / "中文保险库.pbsync")
        (profile / "last-location").write_text(str(vault), encoding="utf-8")
        with client(exe, root) as window:
            visible = lambda i: user.IsWindowVisible(control(window, i))
            verify_landing(window, True, screenshots)
            # 显隐只切换 EDIT 回显，原字段文字与选区保留，窗口失活时恢复遮罩。
            field=control(window,131)
            set_text(field,"fixture")
            send(field,0x00b1,1,4)
            command(window,138)
            assert not send(field,0x00d2,0,0) and window_text(field)=="fixture"
            assert send(field,0x00b0,0,0)==(4<<16|1)
            send(window,0x0006,0,0)
            assert send(field,0x00d2,0,0) and window_text(control(window,138))=="显示解锁凭据"
            # 错误口令清空输入并留在首屏，再经同一个输入框按 Enter 解锁。
            set_text(control(window, 131), "wrong-test-password")
            send(window, 0x0111, 106, control(window, 106))
            wait("错误口令后可重试", lambda: user.IsWindowEnabled(control(window, 131)))
            verify_landing(window, True)
            assert send(control(window, 131), 0x000e, 0, 0) == 0  # WM_GETTEXTLENGTH
            submit_and_check_progress(window, vault, screenshots)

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
            if screenshots:
                from PIL import ImageGrab
                # 展示普通账号；第一个条目的超长备注专用于检查数据库局部写入。
                sample = ctypes.create_unicode_buffer("attachment sample")
                index = send(items, 0x01a2, -1, ctypes.addressof(sample))
                assert index >= 0
                select(items, 105, index)
                def settled_workspace():
                    user.RedrawWindow(window, None, None, 0x0181)
                    frame = ImageGrab.grab(window=window)
                    left, top, _, _ = rect(window)
                    x, y, right, bottom = rect(control(window, 101))
                    pixel = frame.getpixel(((x+3*right)//4-left, (y+4*bottom)//5-top))
                    return frame if pixel[:3] == (218, 235, 225) else None
                wait("密码库侧栏选中背景就位", settled_workspace).save(screenshots / "vault-workspace.png")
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
    parser.add_argument("--private-copy", action="store_true", help=argparse.SUPPRESS)
    args=parser.parse_args()
    if args.private_copy:
        verify_private_copy(args.exe.resolve(), args.seed.resolve())
    else:
        check(args.exe.resolve(), args.seed.resolve(), args.screenshots)
        subprocess.run([sys.executable, "-B", __file__, "--private-copy", "--exe", args.exe, "--seed", args.seed], check=True)
