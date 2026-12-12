"""在隔离配置目录驱动真实 Win32 主窗口，验证最近位置、两类视图共用解锁和手动锁定。"""
import argparse
from contextlib import contextmanager
import ctypes
from ctypes import wintypes
from datetime import datetime
import os
import msvcrt
from pathlib import Path
import socket
import subprocess
import sys
import tempfile
from urllib.parse import quote
from silent_sync_check import command, control, find, rect, send, set_text, user, verify_sync_view, wait
from webdav_clipboard_check import clipboard_text, private_desktop
from webdav_vault_check import MANIFEST, request, serve
from window_corners_check import check_window_corners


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
    """首次三个入口等大；最近页把打开按钮放在路径同行，凭据和下方入口按视觉顺序接受 Tab。"""
    visible = lambda i: bool(user.IsWindowVisible(control(window, i)))
    wait("保险库入口就绪", lambda: visible(122) and visible(117) and visible(130))
    assert visible(131) == recent and visible(106) == recent
    if recent:
        # 两个原生输入框共享当前 DPI 的编辑字体，隐藏或重新显示后也须一致。
        edit_font = send(control(window, 131), 0x0031, 0, 0)  # WM_GETFONT
        assert edit_font and edit_font == send(control(window, 103), 0x0031, 0, 0)
    assert not any(visible(i) for i in (100, 101, 102, 103, 104, 105, 107, 126))
    win_left, _, win_right, _ = rect(window)
    buttons = [control(window, i) for i in (122, 130, 117)]
    cards = [rect(button) for button in (buttons[1:] if recent else buttons)]
    assert [window_text(button) for button in buttons] == [
        "更换文件" if recent else "打开保险库", "新建保险库", "连接 WebDAV"]
    assert all(abs((r-x)-(cards[0][2]-cards[0][0]))<=1 and b-y==cards[0][3]-cards[0][1] for x,y,r,b in cards)
    horizontal = all(y == cards[0][1] for _,y,_,_ in cards)
    for first, second in zip(cards,cards[1:]):
        assert (first[2] < second[0]) if horizontal else (first[0] == second[0] and first[3] < second[1])
    assert abs(cards[0][0]+cards[-1][2]-win_left-win_right) <= 1
    if recent:
        left,top,right,bottom = rect(control(window,106))
        field,eye = (rect(control(window,i)) for i in (131,138))
        assert field[2]<=eye[0]<eye[2]<left and top<=field[1]<field[3]<=bottom
        assert cards[0][0] < field[0] and right < cards[-1][2] and bottom < cards[0][1]
        assert rect(buttons[0])[3]<field[1]
        buttons = buttons[:1]+[control(window,i) for i in (131,138,106,125) if visible(i)]+buttons[1:]
    else:
        assert not visible(138)
    user.GetNextDlgTabItem.argtypes, user.GetNextDlgTabItem.restype = [wintypes.HWND,wintypes.HWND,wintypes.BOOL],wintypes.HWND
    assert all(user.GetNextDlgTabItem(window,a,False) == b for a,b in zip(buttons,buttons[1:]))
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


def verify_start_choices(window, recent=False):
    """实际点击三张原生卡片；取消后应回到原来的首屏并保留当前保险库。"""
    for action, dialog_class in ((122, "#32770"), (130, None), (117, None)):
        if recent and action==122:
            type_masked_password(window,131,"draft")
        assert user.PostMessageW(control(window, action), 0x00f5, 0, 0)  # BM_CLICK
        if action==130:
            wait_create_page(window)
            command(window,721)
            wait("从新建返回原页面",lambda: user.IsWindowVisible(control(window,130)))
            assert bool(user.IsWindowVisible(control(window,131)))==recent
            continue
        if action==117:
            wait_dav_page(window)
            password=control(window,1502)
            assert not send(password,0x000e,0,0) and capture_affinity(window)==0
            type_masked_password(window,1502,"synthetic-secret")
            click_password_eye(window,1502,1602,revealed=True)
            send(window,0x0006,0,0)
            assert send(password,0x00d2,0,0) and capture_affinity(window)==0
            command(window,1721)
            wait("连接页返回原入口",lambda: user.IsWindowVisible(control(window,117)))
            assert not send(password,0x000e,0,0) and not send(password,0x00c6,0,0)
            assert bool(user.IsWindowVisible(control(window,131)))==recent
            continue
        dialog = window_for(window, dialog_class)
        command(dialog, 2)
        wait("取消后回到原页面", lambda: not user.IsWindow(dialog) and user.IsWindowEnabled(window))
        assert bool(user.IsWindowVisible(control(window, 131))) == recent
        if recent:
            # 取消更换文件时保留当前解锁草稿。
            assert send(control(window,131),0x000e,0,0)==len("draft")
            set_text(control(window,131),"")


def verify_management(window, *, remote=False):
    """从已解锁的资料库进入管理页，走真实备份表单的取消路径，并检查宿主恢复输入。"""
    assert not user.IsWindowVisible(control(window, 132))
    verify_sync_view(window)
    assert window_text(control(window, 102)) == "连接与备份"
    command(window,117)
    wait_dav_page(window)
    wait("进入连接页后收起侧栏", lambda: not user.IsWindowVisible(control(window,102)))
    command(window,1721)
    wait("返回原管理页",lambda: user.IsWindowVisible(control(window,102)) and user.IsWindowVisible(control(window,132)))
    command(window, 132)
    dialog = window_for(window, "PBsyncForm")
    wait("备份目标选择就绪", lambda: control(dialog, 500) and not user.IsWindowEnabled(window))
    # 仅本地备份可以恢复到空 WebDAV 目录。
    assert window_text(dialog) == "备份与恢复" and send(control(dialog, 500), 0x0146, 0, 0) == (2 if remote else 3)
    command(dialog, 2)
    wait("取消后返回管理页", lambda: not user.IsWindow(dialog) and user.IsWindowEnabled(window))


def choose_path(owner, button, path, before_save=None):
    command(owner, button)
    dialog = window_for(owner, "#32770")
    # 原生选择器负责模态输入，选址期间宿主也应保持原有亮度。
    assert not user.IsWindowEnabled(owner) and not control(owner, 741)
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


def verify_recovery_document(path, key, location, *, remote=False):
    """从实际 TXT 分离完整密钥，并核对同一份恢复说明中的来源、UTC 时间和保管提示。"""
    lines = path.read_text(encoding="utf-8").splitlines()
    assert lines[0] == "PB Sync 保险库恢复信息"
    if remote:
        assert any(line.startswith("保险库名称：") and line.removeprefix("保险库名称：") for line in lines)
        assert "WebDAV 地址：" + location in lines
    else:
        assert "保险库名称：" + Path(location).stem in lines
        # 系统文件选择器可将临时目录的 8.3 别名展开为长路径，按实际文件身份核对来源。
        location_line = next(line for line in lines if line.startswith("保险库文件位置："))
        saved_location = Path(location_line.removeprefix("保险库文件位置："))
        assert saved_location.is_absolute() and saved_location.samefile(location)
    stamp = next(line.removeprefix("导出时间（UTC）：") for line in lines if line.startswith("导出时间（UTC）："))
    datetime.strptime(stamp, "%Y-%m-%dT%H:%M:%SZ")
    assert lines[lines.index("恢复密钥") + 1] == key and lines.count(key) == 1
    assert any("粘贴到" in line for line in lines) and "分开保管" in lines[-1]


def verify_copy_paints(dialog):
    """在可绘制桌面检查固定内容的真实绘制次数；回放按钮反馈，不写入用户剪贴板。"""
    assert user.RedrawWindow(dialog, None, None, 0x0181)  # 包括子控件，同步完成首次绘制。
    baseline = send(dialog, 0x8014, 0, 0)
    assert baseline > 0, "需要能绘制真实窗口的桌面"
    button, feedback = control(dialog, 611), control(dialog, 711)
    for ok in (True, False, True):
        assert send(dialog, 0x8015, ok, 0)
        assert window_text(button) == ("已复制恢复密钥" if ok else "复制恢复密钥")
        assert window_text(feedback) == ("" if ok else "复制失败，请重试")
        # 仅提交已有脏区，不人为制造整窗重绘；验证复制成功、失败和重试三个状态。
        user.RedrawWindow(dialog, None, None, 0x0180)
        assert send(dialog, 0x8014, 0, 0) == baseline, "复制反馈触发了固定内容的重绘"
    wait("成功图标复位", lambda: window_text(button) == "复制恢复密钥")
    user.RedrawWindow(dialog, None, None, 0x0180)
    assert send(dialog, 0x8014, 0, 0) == baseline, "图标复位触发了固定内容的重绘"


def wait_create_page(window):
    """新建字段直接属于主窗，页面独占内容区域，宿主仍可移动或调整大小。"""
    wait("主窗口新建页",lambda: user.IsWindowVisible(control(window,720)) and
         not any(user.IsWindowVisible(control(window,i)) for i in (106,117,122,130,131)))
    assert user.IsWindowEnabled(window) and user.GetLastActivePopup(window)==window


def capture_affinity(window):
    """读取真实窗口的系统捕获策略，验证敏感状态时无需截取任何画面。"""
    user.GetWindowDisplayAffinity.argtypes = [wintypes.HWND, ctypes.POINTER(wintypes.DWORD)]
    affinity = wintypes.DWORD()
    assert user.GetWindowDisplayAffinity(window, ctypes.byref(affinity)), "无法读取窗口捕获策略"
    return affinity.value


def type_masked_password(window, field_id, value):
    """用合成字符替换当前字段，逐键验证遮罩、窗口可见性及捕获策略，不读取密码明文。"""
    field = control(window, field_id)
    assert user.IsWindowVisible(field) and user.IsWindowEnabled(field)
    assert send(field, 0x00d2, 0, 0) and capture_affinity(window) == 0
    send(field, 0x00b1, 0, -1)  # EM_SETSEL，全选原有的合成草稿。
    for length, char in enumerate(value, 1):
        send(field, 0x0102, ord(char), 1)
        assert send(field, 0x000e, 0, 0) == length and send(field, 0x00d2, 0, 0)
        assert user.IsWindowVisible(field) and not user.IsIconic(window) and capture_affinity(window) == 0


def click_password_eye(window, field_id, eye_id, *, revealed):
    """实际点击原生按钮，只有对应字段的遮罩改变，整窗可见且可捕获，草稿长度保持。"""
    field = control(window, field_id)
    length = send(field, 0x000e, 0, 0)
    send(control(window, eye_id), 0x00f5, 0, 0)  # BM_CLICK
    assert (send(field, 0x00d2, 0, 0) == 0) == revealed
    assert capture_affinity(window) == 0 and send(field, 0x000e, 0, 0) == length
    assert user.IsWindowVisible(field) and not user.IsIconic(window)


def verify_reveal_minimize(window, field_id, eye_id):
    """最小化已显示明文的表单，再还原核对同一控件、自动遮罩及草稿。"""
    field = control(window, field_id)
    length = send(field, 0x000e, 0, 0)
    assert length > 0
    click_password_eye(window,field_id,eye_id,revealed=True)
    send(window, 0x0112, 0xf020, 0)
    wait("主窗最小化", lambda: user.IsIconic(window))
    assert send(field, 0x00d2, 0, 0) and capture_affinity(window) == 0
    send(window, 0x0112, 0xf120, 0)
    wait("原字段已还原", lambda: not user.IsIconic(window) and user.IsWindowVisible(field))
    assert user.IsWindowEnabled(field) and send(field, 0x000e, 0, 0) == length


def verify_unlock_restore(window):
    """逐字输入解锁凭据，验证显隐保留选区、失活恢复圆点，最小化还原后可继续输入。"""
    field=control(window,131)
    assert send(field,0x00d2,0,0) and capture_affinity(window)==0
    send(window,0x0028,field,1)  # WM_NEXTDLGCTL
    for char in "fixture":
        send(field,0x0102,ord(char),1)
        assert not user.IsIconic(window) and capture_affinity(window)==0
    send(field,0x00b1,1,4)
    click_password_eye(window,131,138,revealed=True)
    assert window_text(field)=="fixture"
    assert send(field,0x00b0,0,0)==(4<<16|1)
    send(window,0x0006,0,0)  # 失活时立即遮罩。
    assert send(field,0x00d2,0,0) and capture_affinity(window)==0
    for reveal_before_minimize in (False,True):
        if reveal_before_minimize:
            click_password_eye(window,131,138,revealed=True)
        send(window,0x0112,0xf020,0)  # SC_MINIMIZE
        wait("主窗已最小化",lambda:user.IsIconic(window))
        send(window,0x0112,0xf120,0)  # SC_RESTORE
        wait("解锁表单恢复可用",lambda:not user.IsIconic(window) and user.IsWindowVisible(field) and user.IsWindowEnabled(field))
        assert send(field,0x00d2,0,0) and capture_affinity(window)==0
        assert send(field,0x000e,0,0)==7 and user.GetLastActivePopup(window)==window
    send(field,0x00b1,7,7)
    send(field,0x0102,ord("!"),1)
    assert send(field,0x000e,0,0)==8 and capture_affinity(window)==0
    set_text(field,"")


def verify_unlock_hover(window):
    """在验收客户端中反复穿过凭据框，空值提示、聚焦和已输入三种状态均不能触发宿主重排或补画。"""
    field = control(window, 131)
    for focus, value in ((122, ""), (131, ""), (131, "hover-test")):
        send(window, 0x0028, control(window, focus), 1)  # WM_NEXTDLGCTL
        set_text(field, value)
        assert user.RedrawWindow(window, None, None, 0x0181)
        before = tuple(send(window, 0x8012, metric, 0) for metric in (0, 1))
        for x in (2, 8, 20, 36, 20, 8, 2):
            send(field, 0x0200, 0, (4 << 16) | x)
            send(field, 0x02a3, 0, 0)  # WM_MOUSELEAVE
            send(window, 0x0200, 0, 0)
        user.UpdateWindow(window)
        assert before == tuple(send(window, 0x8012, metric, 0) for metric in (0, 1)), "鼠标经过解锁框时重绘了主窗口"
        assert send(field, 0x000e, 0, 0) == len(value) and send(field, 0x00d2, 0, 0)
    set_text(field, "")


def verify_create_capture(window, screenshots):
    """在隔离配置中验证首字输入和两栏独立显隐，主窗始终可见。"""
    wait("空白新建页允许捕获", lambda: capture_affinity(window) == 0)
    first, second = (control(window, i) for i in (501, 502))
    click_password_eye(window,501,601,revealed=False)
    send(first, 0x0201, 1, 0)  # WM_LBUTTONDOWN / UP
    send(first, 0x0202, 0, 0)
    assert capture_affinity(window) == 0
    send(first, 0x0102, ord("x"), 1)  # WM_CHAR，走原生 EDIT 的首字输入通知。
    assert send(first, 0x000e, 0, 0) == 1 and send(first, 0x00d2, 0, 0) and capture_affinity(window) == 0
    if screenshots:
        from PIL import ImageGrab
        user.RedrawWindow(window, None, None, 0x0181)
        frame = ImageGrab.grab(window=window).convert("RGB")
        colors = {color: count for count, color in frame.getcolors(frame.width * frame.height)}
        assert colors.get((244, 247, 246), 0) > frame.width * frame.height // 8, "未绘制新建页背景"
        assert colors.get((255, 255, 255), 0) > 1000 and colors.get((0, 110, 92), 0) > 100, "未绘制表单或创建按钮"
        screenshots.mkdir(parents=True, exist_ok=True)
        frame.save(screenshots / "vault-create.png")
    type_masked_password(window,502,"fixture")
    verify_reveal_minimize(window,502,602)
    click_password_eye(window,501,601,revealed=True)
    assert send(second,0x00d2,0,0)
    click_password_eye(window,502,602,revealed=True)
    click_password_eye(window,501,601,revealed=False)
    assert not send(second,0x00d2,0,0)
    send(window, 0x0006, 0, 0)  # WM_ACTIVATE / WA_INACTIVE
    assert send(second, 0x00d2, 0, 0) and capture_affinity(window) == 0
    set_text(first, "")
    set_text(second, "")


def verify_create_return(window, root):
    """从最近库进入新建页，保存失败后返回应恢复原解锁页；系统选址期间锁屏也要作废草稿。"""
    original_button = rect(control(window,106))
    recent = (root/"PBsync"/"last-location").read_bytes()
    folder = root/"临时选址"
    folder.mkdir()
    command(window,130)
    wait_create_page(window)
    choose_path(window,500,folder/"未创建.pbsync")
    folder.rename(root/"已移动的目录")
    for i in (501,502):
        set_text(control(window,i),"test-draft")
    command(window,720)
    wait("目录不可用时提示在新建页", lambda: "目录" in window_text(control(window,719)) and user.IsWindowEnabled(control(window,720)))
    assert rect(control(window,500))[3] < rect(control(window,719))[1] < rect(control(window,701))[1]
    command(window,721)
    # 主窗先显示解锁控件，再隐藏新建页错误；等待整次布局结束才检查返回状态。
    wait("返回原解锁页", lambda: user.IsWindowVisible(control(window,131))
         and not user.IsWindowVisible(control(window,719)) and rect(control(window,106)) == original_button)
    assert (root/"PBsync"/"last-location").read_bytes()==recent
    command(window,130)
    wait_create_page(window)
    assert not window_text(control(window,719)) and not send(control(window,501),0x000e,0,0)
    set_text(control(window,501),"discard-on-lock")
    command(window,500)
    picker=window_for(window,"#32770")
    send(window,0x02b1,7,0)  # WTS_SESSION_LOCK
    wait("锁屏关闭选址器并离开新建页",lambda: not user.IsWindow(picker) and user.IsWindowEnabled(window) and user.IsWindowVisible(control(window,131)))
    assert not send(control(window,501),0x000e,0,0) and not send(control(window,501),0x00c6,0,0)  # EM_CANUNDO
    assert (root/"PBsync"/"last-location").read_bytes()==recent


def verify_creation(window, root, *, measure_copy_paints=False, screenshots=None):
    """验证新建页 TXT 的实际内容、取消和重试，以及用同一密钥重开原库。"""
    target = root / "新建恢复测试.pbsync"
    command(window, 130)
    wait_create_page(window)
    verify_create_capture(window, screenshots)
    form = window
    def form_bounds():
        return tuple(rect(control(form, i)) for i in (500,701,501,601,702,502,602,721,720))
    before=form_bounds()
    command(form, 720)
    wait("须先选择保存位置",lambda: window_text(control(form,719))=="请点击「浏览」选择保存位置。")
    assert form_bounds()==before
    command(form, 500)
    picker = window_for(form, "#32770")
    assert capture_affinity(form) == 0
    command(picker, 2)
    wait("取消选址保留新建表单",lambda: not user.IsWindow(picker) and user.IsWindowEnabled(form))
    choose_path(form, 500, target)
    wait("显示选定的保存位置",lambda: window_text(control(form,500)).endswith(target.name))
    assert not window_text(control(form,719)) and form_bounds()==before
    command(form,720)
    wait("主密码为空",lambda: window_text(control(form,719))=="请输入主密码。")
    assert form_bounds()==before
    set_text(control(form, 501), "creation-fixture")
    assert not window_text(control(form,719)) and form_bounds()==before
    command(form,720)
    wait("缺少确认密码",lambda: window_text(control(form,719))=="请再次输入主密码。")
    assert form_bounds()==before
    set_text(control(form, 502), "mismatch")
    command(form, 720)
    wait("两次密码不同仍可在表单重试",lambda: window_text(control(form,719))=="两次输入的主密码不一致。")
    assert form_bounds()==before
    # 跨进程检查遮罩输入只读长度，用户显式显示后再核对合成口令。
    assert not target.exists() and send(control(form,501),0x000e,0,0)==len("creation-fixture")
    command(form,601)
    wait("核对当前主密码",lambda: not send(control(form,501),0x00d2,0,0))
    assert window_text(control(form,501))=="creation-fixture"
    send(form,0x0006,0,0)
    assert send(control(form,501),0x00d2,0,0) and send(control(form,502),0x00d2,0,0)
    set_text(control(form, 502), "creation-fixture")
    # 选址后另一个程序先创建了同名文件。最终发布必须拒绝覆盖，并在保存位置下方提示。
    target.write_bytes(b"existing file")
    last = root / "PBsync" / "last-location"
    remembered = last.read_bytes() if last.exists() else None
    command(form,720)
    wait("创建冲突留在原页面",lambda: "目标已存在" in window_text(control(form,719)) and user.IsWindowEnabled(control(form,720)))
    assert capture_affinity(form) == 0
    assert rect(control(form,500))[3] < rect(control(form,719))[1] < rect(control(form,701))[1]
    assert target.read_bytes()==b"existing file" and (last.read_bytes() if last.exists() else None)==remembered
    assert not user.IsWindowVisible(control(form,131))
    assert all(send(control(form,i),0x000e,0,0)==len("creation-fixture") for i in (501,502))
    target=root/"改名后的保险库.pbsync"
    choose_path(form,500,target)
    wait("重新选址清除冲突",lambda: not window_text(control(form,719)))
    command(form,720)
    def recovery_form():
        current = user.GetLastActivePopup(window)
        return current if current != window and user.IsWindowVisible(current) and control(current, 500) and not control(current, 501) else None
    key_dialog = wait("保存恢复密钥", recovery_form)
    check_window_corners(key_dialog)
    assert capture_affinity(key_dialog) == 0x11
    key = ctypes.create_unicode_buffer(128)
    try:
        assert send(control(key_dialog, 500), 0x000d, len(key), ctypes.addressof(key)) == 44
        field = control(key_dialog, 500)
        class_name = ctypes.create_unicode_buffer(32)
        user.GetClassNameW(field, class_name, len(class_name))
        assert class_name.value.lower() == "static" and not user.GetWindowLongW(field, -16) & 0x10000
        assert rect(field)[2] < rect(control(key_dialog, 611))[0], "复制按钮与只读密钥应并排"
        assert "即可解锁" in window_text(control(key_dialog, 710))
        assert window_text(control(key_dialog, 611)) == "复制恢复密钥"
        assert window_text(control(key_dialog, 612)) == "保存到文件"
        if measure_copy_paints:
            verify_copy_paints(key_dialog)
        command(key_dialog, 612)
        picker = window_for(key_dialog, "#32770")
        command(picker, 2)
        wait("取消保存后返回密钥页", lambda: not user.IsWindow(picker) and user.IsWindowEnabled(key_dialog))
        assert window_text(control(key_dialog, 700)) == "恢复密钥"
        rejected = root / "不应覆盖.pbsync"
        choose_path(key_dialog, 612, rejected)
        # 部分系统选择器会主动补上 .txt；若按原名返回，客户端必须拒绝保险库扩展名。
        suffixed = rejected.with_suffix(".pbsync.txt")
        wait("导出不能覆盖保险库", lambda: ".txt" in window_text(control(key_dialog, 711)) or suffixed.exists())
        assert not rejected.exists()
        if suffixed.exists():
            verify_recovery_document(suffixed, key.value, target)
        exported = root / "恢复材料.txt"
        choose_path(key_dialog, 612, exported)
        wait("导出 UTF-8 文本", lambda: exported.exists() and "文件已保存" in window_text(control(key_dialog, 711)))
        verify_recovery_document(exported, key.value, target)
        assert "creation-fixture" not in exported.read_text(encoding="utf-8"), "恢复材料不能含主密码"
        command(key_dialog, 1)
        wait("确认后可锁定", lambda: user.IsWindowEnabled(window) and user.IsWindowVisible(control(window, 107)))
        command(window, 107)
        wait("回到解锁页", lambda: user.IsWindowVisible(control(window, 131)))
        choose_path(window, 122, target)
        wait("所选保险库使用内联凭据", lambda: user.IsWindowVisible(control(window, 131)) and user.IsWindowEnabled(window))
        verify_unlock_restore(window)
        command(window, 130)
        wait_create_page(window)
        wait("新建空表单恢复可见", lambda: capture_affinity(window) == 0)
        command(window, 721)
        wait("返回所选文件的遮罩解锁页", lambda: user.IsWindowVisible(control(window, 131)) and capture_affinity(window) == 0)
        assert not control(window, 135), "主密码和恢复密钥应共用输入框"
        assert send(control(window, 131), 0x000c, 0, ctypes.addressof(key))
        command(window, 106)
        wait("展示的恢复密钥能解锁", lambda: user.IsWindowVisible(control(window, 107)) and user.IsWindowEnabled(window))
        # 这里只检查应用自己的主密码输入，取消后不会启动系统生物识别。
        command(window,125)
        hello=window_for(window,"PBsyncForm")
        type_masked_password(hello,500,"fixture")
        command(hello,2)
        wait("取消启用 Windows Hello",lambda: not user.IsWindow(hello) and user.IsWindowEnabled(window))
        command(window, 102)
        wait("连接页的补存入口", lambda: user.IsWindowVisible(control(window, 136)))
        for password, expected in (("incorrect", "操作提示"), ("creation-fixture", "保存恢复密钥")):
            command(window, 136)
            verify = window_for(window, "PBsyncForm")
            type_masked_password(verify,500,password)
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


def wait_dav_page(window):
    """连接字段直接位于主窗，进入页面后没有第二层窗体或失去响应的宿主。"""
    wait("页内 WebDAV 连接表单",lambda: user.IsWindowVisible(control(window,1500)) and user.IsWindowVisible(control(window,1720)))
    assert user.IsWindowEnabled(window) and user.GetLastActivePopup(window)==window


def wait_remote_create_page(window, address):
    """连接空目录后直接显示已验证的目标和两个主密码框，无需再次点击新建。"""
    visible=lambda i: bool(user.IsWindowVisible(control(window,i)))
    wait("直接进入远端新建页",lambda: visible(1504) and visible(1505))
    assert visible(1706) and window_text(control(window,1706))==address
    assert not any(visible(i) for i in (1500,1501,1502,1503))
    assert window_text(control(window,1720))=="创建保险库" and not window_text(control(window,1719))


def verify_remote_recovery_export(window, address, remote, target):
    """真实回环服务验证连接失败后在原地重试、空目录无写入、显式恢复及已有库再解锁。"""
    initial_files = set(remote.iterdir())  # 服务启动时已持有目录写锁，连接动作不可新增数据文件。
    command(window,117)
    wait_dav_page(window)
    set_text(control(window,1500),"invalid-address")
    command(window,1720)
    wait("地址有误时就地重试",lambda: window_text(control(window,1719))=="请输入完整的 WebDAV 地址。")
    for field,value in ((1500,address),(1501,"fixture"),(1502,"wrong-fixture")):
        set_text(control(window,field),value)
    visible=lambda i: bool(user.IsWindowVisible(control(window,i)))
    assert all(window_text(control(window,i))==label for i,label in ((1700,"地址"),(1701,"用户名"),(1702,"密码")))
    assert not visible(1503) and not visible(1504) and capture_affinity(window)==0
    command(window,1720)
    wait("服务器认证失败",lambda: window_text(control(window,1719))=="请核对用户名和密码。")
    assert visible(1502) and window_text(control(window,1500))==address
    set_text(control(window,1502),"fixture-only")
    command(window,1720)
    wait_remote_create_page(window,address)
    assert set(remote.iterdir())==initial_files
    # 离开首页后从本地库连接同一个空目录，不得沿用首页的新建动作或自动上传数据。
    command(window,1721)
    wait_dav_page(window)
    command(window,1721)
    wait("返回本地解锁",lambda: visible(131))
    set_text(control(window,131),"creation-fixture")
    command(window,106)
    wait("本地保险库已打开",lambda: visible(107))
    command(window,102)
    wait("备份入口",lambda: visible(132))
    command(window,117)
    wait_dav_page(window)
    for field,value in ((1500,address),(1501,"fixture")): set_text(control(window,field),value)
    type_masked_password(window,1502,"fixture-only")
    verify_reveal_minimize(window,1502,1602)
    command(window,1720)
    wait("本地库连接空目录",lambda: window_text(control(window,1719))=="已连接，此目录中没有保险库。")
    assert window_text(control(window,1720))=="连接" and set(remote.iterdir())==initial_files
    command(window,1721)
    wait("回到本地库管理页",lambda: visible(132))
    command(window,132)
    backup=window_for(window,"PBsyncForm")
    choice=wait("选择备份操作",lambda: control(backup,500))
    assert send(choice,0x014e,2,0)==2
    for field in (501,502): type_masked_password(backup,field,"remote-export-test")
    command(backup,1)
    server=wait("远端恢复目标",lambda: (f if (f:=user.GetLastActivePopup(window))!=window and
                                  window_text(f)=="恢复到空 WebDAV 目录" and control(f,502) else None))
    for field,value in ((500,address),(501,"fixture")): set_text(control(server,field),value)
    type_masked_password(server,502,"fixture-only")
    command(server,1)
    wait("远端备份发布",lambda: (remote/"manifest.pbv").exists() and user.IsWindowEnabled(control(window,117)))
    command(window,117)
    wait_dav_page(window)
    for field,value in ((1500,address),(1501,"fixture"),(1502,"fixture-only")): set_text(control(window,field),value)
    command(window,1720)
    wait("进入远端解锁页",lambda: visible(1503))
    type_masked_password(window,1503,"remote-export-test")
    verify_reveal_minimize(window,1503,1603)
    command(window,1720)
    wait("已打开恢复的远端库",lambda: visible(102) and not visible(1503))
    command(window,102)
    wait("补存远端密钥入口",lambda: visible(136))
    command(window,136)
    verify=window_for(window,"PBsyncForm")
    type_masked_password(verify,500,"remote-export-test")
    command(verify,1)
    recovery=wait("远端密钥窗口",lambda: (f if (f:=user.GetLastActivePopup(window))!=window and
                                   control(f,612) else None))
    wait("恢复窗口首次显示",lambda: user.IsWindowVisible(recovery))
    assert window_text(recovery)=="保存恢复密钥" and capture_affinity(recovery)==0x11
    check_window_corners(recovery)
    choose_path(recovery,612,target)
    wait("WebDAV 恢复文件已保存",lambda: target.exists() and "文件已保存" in window_text(control(recovery,711)))
    verify_recovery_document(target,window_text(control(recovery,500)),address,remote=True)
    document=target.read_text(encoding="utf-8")
    assert "fixture-only" not in document and "remote-export-test" not in document
    command(recovery,1)
    wait("返回已创建的远端保险库",lambda: not user.IsWindow(recovery) and user.IsWindowEnabled(window))
    send(window,0x02b1,7,0)
    wait("最近的远端保险库",lambda: user.IsWindowVisible(control(window,131)))
    set_text(control(window,131),"remote-export-test")
    command(window,106)
    wait_dav_page(window)
    assert window_text(control(window,1500))==address and not visible(1503) and not visible(1504)
    set_text(control(window,1501),"fixture")
    set_text(control(window,1502),"fixture-only")
    command(window,1720)
    wait("同一远端保险库重新解锁",lambda: not user.IsWindowVisible(control(window,1500)) and visible(102))
    # 从连接入口打开已有库，服务器认证与保险库解锁之间可单独重试。
    send(window,0x02b1,7,0)
    wait("回到最近库",lambda: visible(131))
    command(window,117)
    wait_dav_page(window)
    for field,value in ((1500,address),(1501,"fixture"),(1502,"fixture-only")): set_text(control(window,field),value)
    command(window,1720)
    wait("已有库只需解锁",lambda: visible(1503) and not visible(1504) and not visible(1502))
    assert window_text(control(window,1720))=="解锁" and window_text(control(window,1703))=="主密码或恢复密钥"
    set_text(control(window,1503),"wrong-master")
    command(window,1720)
    wait("仅在解锁页提示核对凭据",lambda: window_text(control(window,1719))=="无法解锁，请核对主密码或恢复密钥。")
    set_text(control(window,1503),"remote-export-test")
    command(window,1720)
    wait("重试成功",lambda: visible(102) and not visible(1503))



def verify_home_remote_creation(window, base, default, port):
    """首页连接空目录直接进入新建。取消、无效输入和并发抢先发布均不能覆盖远端清单。"""
    visible=lambda i: bool(user.IsWindowVisible(control(window,i)))
    def enter_home():
        send(window,0x02b1,7,0)
        wait("回到解锁页",lambda: visible(131))
        command(window,117)
        wait_dav_page(window)
        set_text(control(window,1501),"fixture")
        set_text(control(window,1502),"fixture-only")

    def connect_empty(address):
        set_text(control(window,1500),address)
        command(window,1720)
        wait_remote_create_page(window,address)

    enter_home()
    set_text(control(window,1500),base)
    command(window,1720)
    wait("非空目录不能新建",lambda: "已有其他内容" in window_text(control(window,1719)))
    assert window_text(control(window,1720))=="连接"
    fresh=default/"fresh"
    initial=set(fresh.iterdir())
    connect_empty(base+"fresh/")
    set_text(control(window,1504),"discarded-secret")
    command(window,1721)
    wait_dav_page(window)
    assert set(fresh.iterdir())==initial and window_text(control(window,1504))==""
    # 后续重新连接使用原服务器密码，以认证结果验证凭据保留，避免跨进程读取遮罩字段。
    assert [window_text(control(window,i)) for i in (1500,1501)]==[base+"fresh/","fixture"]
    set_text(control(window,1500),base+"missing/")
    command(window,1720)
    wait("不存在的目录不能新建",lambda: "找不到目录" in window_text(control(window,1719)))
    assert visible(1500) and window_text(control(window,1720))=="连接"
    connect_empty(base+"fresh/")
    type_masked_password(window,1504,"home-create-test")
    type_masked_password(window,1505,"different")
    click_password_eye(window,1504,1604,revealed=True)
    assert send(control(window,1505),0x00d2,0,0)
    click_password_eye(window,1505,1605,revealed=True)
    click_password_eye(window,1504,1604,revealed=False)
    assert not send(control(window,1505),0x00d2,0,0)
    click_password_eye(window,1505,1605,revealed=False)
    command(window,1720)
    wait("确认密码不符",lambda: "不一致" in window_text(control(window,1719)))
    assert set(fresh.iterdir())==initial
    set_text(control(window,1505),"home-create-test")
    command(window,1720)
    recovery=window_for(window,"PBsyncForm")
    wait("显示新库的恢复密钥",lambda: control(recovery,612) and window_text(control(recovery,500)))
    key=window_text(control(recovery,500))
    assert (fresh/MANIFEST).is_file()
    command(recovery,1)
    wait("新库进入工作区",lambda: not user.IsWindow(recovery) and visible(102))

    enter_home()
    connect_empty(base+"race/")
    # 模拟另一台设备在用户填写密码期间发布一个可实际解锁的库，通过真实服务写入，清单最后提交。
    for obj in [*fresh.glob("*.pbo"),fresh/MANIFEST]:
        assert request(port,"PUT","race/"+obj.name,obj.read_bytes(),**{"If-None-Match":"*"})[0]==201
    set_text(control(window,1504),"competing-master")
    set_text(control(window,1505),"competing-master")
    command(window,1720)
    wait("已被其他设备创建时改为解锁",lambda: visible(1503) and not visible(1504))
    assert window_text(control(window,1503))=="" and (default/"race"/MANIFEST).read_bytes()==(fresh/MANIFEST).read_bytes()
    set_text(control(window,1503),key)
    command(window,1720)
    wait("原密钥仍可打开已有库",lambda: visible(102) and not visible(1503))


def check_remote_export(window, service, root):
    """服务和 GUI 都只访问回环临时库；运行脚本时可显式选择配套的 WebDAV 程序。"""
    with socket.socket() as reserved:
        reserved.bind(("127.0.0.1", 0))
        port = reserved.getsockname()[1]
    default = root / "default"
    folder = default / "工作 资料"
    with serve(service, default, port, [folder.name,"fresh","race"]):
        base = f"http://127.0.0.1:{port}/dav/"
        address = base+quote(folder.name)+"/"
        verify_remote_recovery_export(window, address, folder, root / "WebDAV 恢复材料.txt")
        verify_home_remote_creation(window,base,default,port)
        assert not (default / "manifest.pbv").exists()


def window_text(hwnd):
    value = ctypes.create_unicode_buffer(send(hwnd,0x000e,0,0)+1)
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
            copy_button = control(key_form, 611)
            assert user.OpenClipboard(None)
            try:
                assert user.PostMessageW(copy_button, 0x00f5, 0, 0)  # BM_CLICK
                wait("剪贴板占用可重试", lambda: "复制失败" in window_text(control(key_form, 711)))
                assert window_text(copy_button) == "复制恢复密钥"
            finally:
                user.CloseClipboard()
            assert user.PostMessageW(copy_button, 0x00f5, 0, 0)
            wait("成功对勾", lambda: window_text(copy_button) == "已复制恢复密钥")
            assert window_text(control(key_form, 700)) == "恢复密钥" and not window_text(control(key_form, 711))
            assert clipboard_text() == window_text(control(key_form, 500))
            assert user.IsClipboardFormatAvailable(user.RegisterClipboardFormatW("ExcludeClipboardContentFromMonitorProcessing"))
            wait("图标恢复可复制状态", lambda: window_text(copy_button) == "复制恢复密钥")
            command(key_form, 1)
            wait("返回应用", lambda: user.IsWindowEnabled(window))
            user.PostMessageW(window, 0x0010, 0, 0)
            exited(proc, 0)


def check_inline_unlock(window, vault, screenshots=None):
    """暂持合成 SQLite 读锁，确认等待期间只有原按钮显示忙碌，表单位置固定且不可重复提交。"""
    with vault.open("r+b") as file:
        file.seek(0x40000000)
        msvcrt.locking(file.fileno(), msvcrt.LK_NBLCK, 512)
        try:
            ids = (106,117,122,130,131,138)
            positions = {i:rect(control(window,i)) for i in ids}
            field = control(window, 131)
            # 按实际输入顺序聚焦再按 Enter。WM_SETTEXT 本身不会把键盘焦点交给输入框。
            send(field, 0x0201, 1, 0x00080008)
            send(field, 0x0202, 0, 0x00080008)
            set_text(field, "测试口令")
            assert user.PostMessageW(field, 0x0100, 0x0d, 0)
            wait("原按钮进入解锁状态",lambda: window_text(control(window,106))=="解锁中" and not user.IsWindowEnabled(field))
            assert not control(window,134) and not window_text(field)
            assert all(user.IsWindowVisible(control(window,i)) and not user.IsWindowEnabled(control(window,i)) and
                       rect(control(window,i))==positions[i] for i in ids)
            assert not any(user.IsWindowVisible(control(window,i)) for i in (100,101,102))
            send(window,0x0111,106,control(window,106))
            assert window_text(control(window,106))=="解锁中"
            if screenshots:
                from PIL import ImageGrab
                user.RedrawWindow(window, None, None, 0x0181)
                ImageGrab.grab(window=window).save(screenshots / "vault-unlocking.png")
        finally:
            file.seek(0x40000000)
            msvcrt.locking(file.fileno(), msvcrt.LK_UNLCK, 512)


def check_recovery_desktop(exe, webdav_service):
    """专用测试客户端可与日常客户端并存；另建可绘制桌面驱动原生文件选择器。"""
    if exe.name.casefold() != "windowcheck.exe":
        raise ValueError("--recovery-only 需要指定测试构建 WindowCheck.exe")
    with tempfile.TemporaryDirectory(prefix="pbsync-recovery-") as tmp:
        os.environ["LOCALAPPDATA"] = tmp
        with private_desktop(exe, shell_dialogs=True) as (launch, exited):
            proc = launch()
            window = wait("隔离的恢复密钥测试窗口", lambda: find(proc.pid, "PBsyncMainWindow"))
            verify_creation(window, Path(tmp), measure_copy_paints=True)
            if webdav_service:
                check_remote_export(window, webdav_service, Path(tmp))
            user.PostMessageW(window, 0x0010, 0, 0)
            exited(proc, 0)


def check(exe, seed, screenshots, webdav_service=None):
    if user.FindWindowW("PBsyncMainWindow", None):
        raise RuntimeError("此测试需要空闲的 PBsync 客户端会话")
    with tempfile.TemporaryDirectory(prefix="pbsync-home-") as tmp:
        root = Path(tmp)
        profile = root / "PBsync"
        profile.mkdir()
        with client(exe, root) as window:
            check_window_corners(window, resize=True)
            verify_landing(window, False, screenshots)
            # 即使已排队的导航命令送达，锁定状态也不能显示资料库或配对控件。
            send(window, 0x0111, 102, control(window, 102))
            verify_landing(window, False)
            verify_start_choices(window)
            verify_creation(window, root, measure_copy_paints=exe.name.casefold() == "windowcheck.exe", screenshots=screenshots)
            if webdav_service:
                check_remote_export(window, webdav_service, root)
        subprocess.run([seed, root], check=True, timeout=30)
        # 用实际长路径打开同一合成库，验证展示省略后仍能读写原文件。
        nested = root / "个人资料" / "项目归档" / "用于验证中间省略的长目录名称" / "收藏夹与密码"
        nested.mkdir(parents=True)
        vault = (root / "中文保险库.pbsync").rename(nested / "中文保险库.pbsync")
        (profile / "last-location").write_text(str(vault), encoding="utf-8")
        with client(exe, root) as window:
            visible = lambda i: user.IsWindowVisible(control(window, i))
            verify_landing(window, True, screenshots)
            if exe.name.casefold() == "windowcheck.exe":
                verify_unlock_hover(window)
            verify_create_return(window,root)
            verify_start_choices(window, recent=True)
            verify_unlock_restore(window)
            field=control(window,131)
            # 错误提示出现和重新键入后，整张表单及三个入口必须保持原屏幕位置。
            def unlock_bounds():
                return tuple(rect(control(window, n)) for n in (131, 138, 106, 122, 130, 117))
            initial_bounds = unlock_bounds()
            set_text(control(window, 131), "wrong-test-password")
            send(window, 0x0111, 106, control(window, 106))
            wait("错误口令后可重试", lambda: user.IsWindowEnabled(control(window, 131)))
            verify_landing(window, True)
            assert send(control(window, 131), 0x000e, 0, 0) == 0  # WM_GETTEXTLENGTH
            assert unlock_bounds() == initial_bounds
            set_text(field, "retry")
            assert unlock_bounds() == initial_bounds
            check_inline_unlock(window, vault, screenshots)

            wait("已解锁收藏夹",lambda:visible(107) and visible(104))
            verify_management(window)
            command(window,100)
            wait("返回收藏夹",lambda:visible(104) and not visible(132))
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
    parser.add_argument("--webdav-service", type=Path, help="同时核对真实 WebDAV 地址的恢复文件")
    parser.add_argument("--recovery-only", action="store_true", help="使用 WindowCheck 在隔离桌面验证恢复密钥")
    parser.add_argument("--private-copy", action="store_true", help=argparse.SUPPRESS)
    args=parser.parse_args()
    if args.private_copy:
        verify_private_copy(args.exe.resolve(), args.seed.resolve())
    else:
        if args.recovery_only:
            check_recovery_desktop(args.exe.resolve(), args.webdav_service)
        else:
            check(args.exe.resolve(), args.seed.resolve(), args.screenshots, args.webdav_service)
        subprocess.run([sys.executable, "-B", __file__, "--private-copy", "--exe", args.exe, "--seed", args.seed], check=True)
        print("Windows recovery key checks passed")
