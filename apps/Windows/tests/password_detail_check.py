"""用临时保险库验收详情页原生按钮、键盘菜单、锁定和窄窗口布局，预览仅含合成数据。"""
import argparse
import ctypes
from pathlib import Path
import tempfile
import time

from PIL import ImageGrab
from silent_sync_check import open_stable_form
from vault_home_check import choose_path, client, command, control, find, rect, send, set_text, user, wait, window_for, window_text


def check_quiet_header(window):
    """只读取临时库窗口，确认页标题已绘制，标题下的空闲状态区没有解锁、库名或保存提示。"""
    dpi = user.GetDpiForWindow(window)
    px = lambda n: (n * dpi + 48) // 96
    user.RedrawWindow(window, None, None, 0x0181)
    frame = ImageGrab.grab(window=window).convert("RGB")

    def band(top, bottom):
        return frame.crop((px(234), px(top), px(425), px(bottom)))

    assert band(50, 88).getcolors(1) is None, "页标题应可见"
    assert band(93, 116).getcolors(1) is not None, "空闲时不应在标题下重复提示"


def select_action(window, action):
    """驱动真实弹出菜单，两项操作之间须有分隔，回车执行当前高亮项。"""
    command(window, 137)
    pid = ctypes.c_ulong()
    user.GetWindowThreadProcessId(window, ctypes.byref(pid))
    def active_menu():
        # 连续打开原生菜单时，前一次正在消失的窗口可能仍可枚举。每次重新定位并核对菜单内容。
        popup = find(pid.value, "#32768")
        handle = send(popup, 0x01e1, 0, 0) if popup else None
        if handle and user.GetMenuItemID(handle, 0) == 133:
            return popup, handle
        return None
    popup, menu = wait("获取条目菜单", active_menu)
    assert user.GetMenuItemCount(menu) == 3
    assert user.GetMenuItemID(menu, 0) == 133 and user.GetMenuState(menu, 1, 0x400) & 0x800
    assert user.GetMenuItemID(menu, 2) == 111
    for _ in range(3):
        if user.GetMenuState(menu, action, 0) & 0x80:
            break
        previous = user.GetMenuState(menu, 133, 0)
        assert user.PostMessageW(popup, 0x0100, 0x28, 1)
        wait("菜单高亮已变化", lambda: user.GetMenuState(menu, 133, 0) != previous or user.GetMenuState(menu, action, 0) & 0x80)
    assert user.GetMenuState(menu, action, 0) & 0x80
    assert user.PostMessageW(popup, 0x0100, 0x0d, 1)
    form = window_for(window, "PBsyncForm")
    assert not user.IsWindowEnabled(window) and not control(window, 741), "附件和删除确认应保持宿主亮度"
    return form


def check(exe, preview):
    if user.FindWindowW("PBsyncMainWindow", None):
        raise RuntimeError("此验收需要空闲的客户端会话。")
    with tempfile.TemporaryDirectory(prefix="pbsync-detail-") as tmp, client(exe, tmp) as window:
        visible = lambda i: bool(user.IsWindowVisible(control(window, i)))
        command(window,130)
        wait("主窗口新建页",lambda: visible(720))
        form = window
        choose_path(form,500,Path(tmp) / "示例保险库.pbsync")
        for i in (501, 502):
            set_text(control(form, i), "detail-test-only")
        command(form, 720)
        wait("结束创建", lambda: not visible(720))
        key_form = window_for(window, "PBsyncForm")
        assert window_text(key_form) == "保存恢复密钥"
        assert not user.IsWindowEnabled(window) and not control(window, 741), "只读提示应保持宿主亮度"
        command(key_form, 1)
        wait("打开资料库", lambda: visible(107) and user.IsWindowEnabled(window))
        check_quiet_header(window)
        command(window, 101)
        wait("空密码库", lambda: not visible(104) and not visible(137))
        check_quiet_header(window)
        listing = control(window, 105)
        for count, (title, host, name, memo) in enumerate([
            ("项目文档", "docs.example.test", "editor", ""),
            ("团队邮箱", "mail.example.test", "design@example.test", "用于接收项目通知。"),
        ], 1):
            command(window, 106)
            form = window_for(window, "PBsyncForm")
            for i, value in enumerate((title, "https://" + host, name, "example-only", memo)):
                set_text(control(form, 500 + i), value)
            command(form, 1)
            wait("保存登录条目", lambda: not user.IsWindow(form) and send(listing, 0x018b, 0, 0) == count)
        assert visible(110) and visible(137) and visible(115) and not visible(111) and not visible(133)
        dpi = user.GetDpiForWindow(window)
        px = lambda n: (n * dpi + 48) // 96
        for width in (980, 1160):
            left, top, _, _ = rect(window)
            assert user.MoveWindow(window, left, top, px(width), px(742), True)
            edit, more, eye = (rect(control(window, i)) for i in (110, 137, 115))
            assert edit[1::2] == more[1::2] and edit[2] + px(7) <= more[0]
            assert eye[1] > more[3] and eye[2] <= more[2] and eye[2] - eye[0] >= px(36)
        assert window_text(control(window, 115)) == "显示密码"
        # 等待新增行的 190 ms 动画结束，只测打开及关闭编辑窗引起的变化。
        time.sleep(0.3)
        if preview:
            preview.parent.mkdir(parents=True, exist_ok=True)
            user.RedrawWindow(window, None, None, 0x0181)
            ImageGrab.grab(window=window).save(preview)
        pid = ctypes.c_ulong()
        user.GetWindowThreadProcessId(window, ctypes.byref(pid))
        form = open_stable_form(window, pid.value, 110, "编辑密码", require_pixels=True)
        assert window_text(control(form, 500)) == "团队邮箱"
        set_text(control(form, 500), "改名后的邮箱")
        command(form, 1)
        wait("编辑已保存", lambda: not user.IsWindow(form) and user.IsWindowEnabled(window))
        check_quiet_header(window)
        # 双击沿用当前选中项。取消后直接操作右侧眼睛，可发现详情被提前清空的回归。
        assert user.PostMessageW(window, 0x0111, 105 | (2 << 16), listing)
        form = window_for(window, "PBsyncForm")
        assert window_text(control(form, 500)) == "改名后的邮箱"
        command(form, 2)
        wait("双击编辑取消后返回详情", lambda: not user.IsWindow(form) and user.IsWindowEnabled(window))
        # 明文只属于当前选中项，切换条目后图标和辅助功能动作必须一起复位。
        command(window, 115)
        wait("已展开", lambda: window_text(control(window, 115)) == "隐藏密码")
        other = 1 - send(listing, 0x0188, 0, 0)
        assert send(listing, 0x0186, other, 0) == other
        send(window, 0x0111, 105 | (1 << 16), listing)
        assert window_text(control(window, 115)) == "显示密码"
        form = select_action(window, 133)
        assert window_text(form) == "条目附件"
        command(form, 2)
        wait("关闭附件", lambda: not user.IsWindow(form))
        form = select_action(window, 111)
        assert window_text(form) == "移到回收站" and send(listing, 0x018b, 0, 0) == 2
        command(form, 2)
        wait("取消后保留条目", lambda: not user.IsWindow(form) and send(listing, 0x018b, 0, 0) == 2)
        form = select_action(window, 111)
        command(form, 1)
        wait("确认后移入回收站", lambda: not user.IsWindow(form) and send(listing, 0x018b, 0, 0) == 1)
        command(window, 108)
        wait("回收站", lambda: window_text(control(window, 108)) == "返回条目")
        assert send(listing, 0x0186, 0, 0) == 0
        send(window, 0x0111, 105 | (1 << 16), listing)
        assert visible(114) and not any(visible(i) for i in (110, 115, 137))
        command(window, 114)
        wait("已从回收站恢复", lambda: send(listing, 0x018b, 0, 0) == 0)
        command(window, 108)
        wait("返回密码库", lambda: visible(137) and send(listing, 0x018b, 0, 0) == 2)
        # 锁定前打开的菜单必须随会话关闭。
        command(window, 137)
        popup = window_for(window, "#32768")
        send(window, 0x02b1, 7, 0)
        wait("锁定后关闭菜单", lambda: not user.IsWindow(popup) and not visible(137) and visible(131))
    print("Password detail, native action menu, concealment and narrow layout passed")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--exe", type=Path, default=Path("build/windows/PBsync.exe"))
    parser.add_argument("--preview", type=Path)
    args = parser.parse_args()
    check(args.exe.resolve(), args.preview)
