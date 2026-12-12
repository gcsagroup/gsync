"""在 Windows 上驱动 WindowCheck 验证静默同步。临时目录、回环服务与密钥均为一次性测试数据。"""
import base64
import ctypes as c
from ctypes import wintypes as w
import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import threading
import time
import uuid

from cryptography.hazmat.primitives.ciphers.aead import AESGCM

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / 'services/local'))
from server import StorageServer, Handler

user = c.windll.user32
user.SetThreadDpiAwarenessContext(c.c_void_p(-4))
user.SendMessageW.argtypes = [w.HWND, w.UINT, w.WPARAM, w.LPARAM]
user.SendMessageW.restype = w.LPARAM
user.PostMessageW.argtypes = user.SendMessageW.argtypes
user.GetDlgItem.argtypes = [w.HWND, c.c_int]
user.GetDlgItem.restype = w.HWND
send = user.SendMessageW
control = user.GetDlgItem
user.GetDC.argtypes = [w.HWND]
user.GetDC.restype = w.HDC
user.ReleaseDC.argtypes = [w.HWND, w.HDC]
get_pixel = c.windll.gdi32.GetPixel
get_pixel.argtypes = [w.HDC, c.c_int, c.c_int]
get_pixel.restype = w.DWORD
password = 'synthetic-window-test'
note_title = 'Example 22 · ' + '合成长标题' * 16
note_text = '只读备注样本'

class MonitorInfo(c.Structure):
    _fields_ = [('size', w.DWORD), ('monitor', w.RECT), ('work', w.RECT), ('flags', w.DWORD)]


def wait(label, predicate):
    deadline = time.monotonic() + 10
    while time.monotonic() < deadline:
        result = predicate()
        if result:
            return result
        time.sleep(.01)
    raise AssertionError(label)


def find(pid, name):
    """只在本次测试启动的进程内寻找指定窗口，以免操作其他已打开的保险库。"""
    found = []

    @c.WINFUNCTYPE(w.BOOL, w.HWND, w.LPARAM)
    def visit(hwnd, _):
        owner = w.DWORD()
        user.GetWindowThreadProcessId(hwnd, c.byref(owner))
        cls = c.create_unicode_buffer(64)
        user.GetClassNameW(hwnd, cls, len(cls))
        if owner.value == pid and cls.value == name and user.GetWindowLongW(hwnd, -16) & 0x10000000:
            found.append(hwnd)
            return False
        return True

    user.EnumWindows(visit, 0)
    return next(iter(found), None)


def set_text(hwnd, text):
    buffer = c.create_unicode_buffer(text)
    assert send(hwnd, 0x000C, 0, c.addressof(buffer))


def command(hwnd, button):
    assert user.PostMessageW(hwnd, 0x111, button, control(hwnd, button))


def rect(hwnd):
    bounds = w.RECT()
    assert user.GetWindowRect(hwnd, c.byref(bounds))
    return bounds.left, bounds.top, bounds.right, bounds.bottom


def screen_point(x, y):
    return (x & 0xffff) | ((y & 0xffff) << 16)


def click_caption(hwnd, action, expected_hit, inside=True):
    """走原生鼠标捕获和释放路径，支持验证移出关闭按钮再松开。"""
    button = control(hwnd, action)
    x1, y1, x2, y2 = rect(button)
    x, y = (x1+x2)//2, (y1+y2)//2
    point = screen_point(x, y)
    hit = send(hwnd, 0x0084, 0, point)
    assert hit == expected_hit, (action, hit, expected_hit, rect(hwnd), (x1, y1, x2, y2))
    assert user.PostMessageW(hwnd, 0x00a1, expected_hit, point)
    local = screen_point(x-x1 if inside else -32, y-y1)
    assert user.PostMessageW(button, 0x0200, 1, local)
    assert user.PostMessageW(button, 0x0202, 0, local)


def verify_form(owner, form, expected_title, body_control=500, single_button=False):
    """核对真正的首次显示记录、宿主工作区和无边框命中区域，不读取或截取输入内容。"""
    title = c.create_unicode_buffer(64)
    user.GetWindowTextW(form, title, len(title))
    assert title.value == expected_title
    assert user.GetWindow(form, 4) == owner and not user.IsWindowEnabled(owner), '弹窗应由已禁用的主窗口持有'
    assert not user.GetWindowLongW(form, -16) & (0x00c00000 | 0x00040000), '表单残留系统边框'
    assert not user.GetWindowLongW(form, -20) & 1, '表单残留模态边框'
    left, top, right, bottom = rect(form)
    origin = w.POINT()
    assert user.ClientToScreen(form, c.byref(origin)) and (origin.x, origin.y) == (left, top)
    monitor = MonitorInfo()
    monitor.size = c.sizeof(monitor)
    assert user.GetMonitorInfoW(user.MonitorFromWindow(owner, 2), c.byref(monitor))
    work = monitor.work
    x1, y1, x2, y2 = rect(owner)
    width, height = right - left, bottom - top
    x = min(max(x1 + int((x2-x1-width)/2), work.left), work.right-width)
    y = min(max(y1 + int((y2-y1-height)/2), work.top), work.bottom-height)
    assert (left, top) == (x, y) and left >= work.left and top >= work.top, '未在宿主工作区居中或贴边'
    assert send(form, 0x8013, 0, 0) == 0, '弹窗从首次显示到可交互期间发生了位移'
    assert send(form, 0x0084, 0, screen_point(left + width//2, top + 12)) == 2, '标题区应可拖动'
    actions = [(0xf060, 20), (body_control, 1), (1, 1)]
    if single_button:
        assert not control(form, 2), '只读提示只需一个确认按钮'
    else:
        actions.append((2, 1))
    for action, expected in actions:
        bx, by, ex, ey = rect(control(form, action))
        assert left <= bx < ex <= right and top <= by < ey <= bottom
        assert send(form, 0x0084, 0, screen_point((bx+ex)//2, (by+ey)//2)) == expected
    dpi = user.GetDpiForWindow(form)
    caption_bottom = rect(control(form, 0xf060))[3]
    assert rect(control(form, body_control))[1] >= caption_bottom + (16*dpi+48)//96
    assert rect(control(form, body_control))[3] < rect(control(form, 1))[1], '正文不可进入底部操作区'
    assert not control(owner, 741), '模态表单不应在宿主上创建整窗遮罩'


def verify_activation_edges(hwnd):
    """普通窗只保留一物理像素轮廓，最大化时内容贴边；切换焦点不应出现粗灰边。"""
    left, top, right, bottom = rect(hwnd)
    width, height = right-left, bottom-top
    cx, cy = width//2, height//2
    edges = [((0, cy), (1, cy), (14, cy)), ((width-1, cy), (width-2, cy), (width-15, cy)),
             ((cx, 0), (cx, 1), (cx, 14)), ((cx, height-1), (cx, height-2), (cx, height-15))]
    user.GetWindowDC.restype = w.HDC
    user.UpdateWindow(hwnd)
    for active in (False, True):
        send(hwnd, 0x0086, active, 0)
        send(hwnd, 0x0085, 1, 0)
        c.windll.dwmapi.DwmFlush()
        dc = user.GetWindowDC(hwnd)
        assert dc
        try:
            def distance(a, b):
                return max(abs(((a >> shift) & 255) - ((b >> shift) & 255)) for shift in (0, 8, 16))
            for outer, adjacent, inner in edges:
                line, neighbor, surface = (get_pixel(dc, *p) for p in (outer, adjacent, inner))
                assert 0xffffffff not in (line, neighbor, surface) and distance(neighbor, surface) <= 4
                assert (distance(line, neighbor) <= 3) == bool(user.IsZoomed(hwnd)), ('窗口轮廓', active, outer, line, surface)
            # 跨过原侧栏和旧页首的位置应呈连续底色，两个远端角落体现整窗渐变。
            dpi = user.GetDpiForWindow(hwnd)
            side = (208*dpi + 48)//96
            assert distance(get_pixel(dc,side-2,cy), get_pixel(dc,side+2,cy)) <= 3
            assert distance(get_pixel(dc,10,10), get_pixel(dc,width-12,height-12)) >= 12
        finally:
            user.ReleaseDC(hwnd, dc)

def verify_landing(hwnd, has_archive):
    """按实际 DPI 和内容区检查连接、恢复及解锁按钮的居中、间距与可见性。"""
    left, top, right, bottom = rect(hwnd)
    dpi = user.GetDpiForWindow(hwnd)
    px = lambda value: (value*dpi + 48)//96
    main = control(hwnd, 106)
    backup = control(hwnd, 122)
    assert user.IsWindowVisible(main) and bool(user.IsWindowVisible(backup)) != has_archive
    x1, y1, x2, y2 = rect(main)
    group_right = x2
    if not has_archive:
        bx1, by1, bx2, by2 = rect(backup)
        if by1 == y1:
            assert bx1 - x2 >= px(8) and by2 == y2
            group_right = bx2
        else:
            assert by1 > y2 and by2 < bottom and abs(bx1 + bx2 - x1 - x2) <= 2
    assert abs(x1 + group_right - (left + px(208) + right)) <= 2
    assert left + px(208) < x1 < x2 < right and (top+bottom)//2 < y1 < y2 < bottom


def icon_ink(hwnd, left, top, right, bottom):
    """只采样图标区域的深色像素，排除选中背景、焦点框和标题。"""
    user.UpdateWindow(hwnd)
    dc = user.GetDC(hwnd)
    assert dc
    try:
        pixels = (get_pixel(dc, x, y) for y in range(top, bottom) for x in range(left, right))
        dark = [p for p in pixels if max(p & 255, (p >> 8) & 255, (p >> 16) & 255) < 165]
        return len(dark), sum(((p >> 8) & 255) > (p & 255) + 35 for p in dark)
    finally:
        user.ReleaseDC(hwnd, dc)


def verify_tab_transition(hwnd):
    """从收藏夹切到密码库，采样行间经过的底色，同时检查共用备份按钮的文字一直可见。"""
    books, vault, backup = (control(hwnd, id) for id in (100, 101, 122))
    dpi = user.GetDpiForWindow(hwnd)
    px = lambda value: (value*dpi + 48)//96
    left, top, right, bottom = rect(books)
    x, middle, gap = right-left-px(18), px(22), bottom-top-1

    def pixel(button, x, y):
        dc = user.GetDC(button)
        assert dc
        try:
            return get_pixel(dc, x, y)
        finally:
            user.ReleaseDC(button, dc)

    # 从最小化还原后，窗口几何位置会先于桌面合成就绪；以按钮实际呈现为采样起点。
    face = 210 | (231 << 8) | (218 << 16)
    wait('收藏夹和备份按钮首帧', lambda: pixel(books, x, middle) == face
         and pixel(books, x, gap) != face and pixel(vault, x, middle) != face
         and pixel(backup, px(8), middle) == 0xffffff)
    # 从实际文字中找一个深色笔画，避免字体版本及 DPI 改变固定字符的坐标。
    dc = user.GetDC(backup)
    assert dc
    try:
        stroke = next((x, y) for y in range(px(14), px(28)) for x in range(px(24), px(120))
                      if (get_pixel(dc, x, y) & 255) < 80)
    finally:
        user.ReleaseDC(backup, dc)
    motion = w.BOOL()
    user.SystemParametersInfoW(0x1042, 0, c.byref(motion), 0)
    command(hwnd, 101)
    crossed_gap = False

    def arrived():
        nonlocal crossed_gap
        crossed_gap |= pixel(books, x, gap) == face
        assert (pixel(backup, *stroke) & 255) < 80, '共享按钮切换时丢失文字'
        return pixel(vault, x, middle) == face and pixel(books, x, gap) != face

    wait('选中背景停在密码库', arrived)
    assert crossed_gap or not motion.value, '动画开启时，选中背景应连续穿过两行之间'


def verify_navigation(hwnd):
    """对比真实导航图形的着色面积，选中为实心，切走后恢复空心。"""
    dpi = user.GetDpiForWindow(hwnd)
    def ink(action):
        button = control(hwnd, action)
        _, y1, _, y2 = rect(button)
        scale = lambda v: (v*dpi+48)//96
        half = scale(12)
        return icon_ink(button, scale(13), (y2-y1)//2-half, scale(38), (y2-y1)//2+half)
    outlines, filled = {}, {}
    for active in (100,101,102):
        command(hwnd,active)
        wait('选中导航图标',lambda:ink(active)[1] > 8)
        for action in (100,101,102):
            count, green = ink(action)
            if action == active:
                filled[action] = count
            else:
                # ClearType 可能在细线两侧留下少量偏绿的次像素，未选中时不应有成片填色。
                assert green < 8, ('未选中图标仍有填色',action,green)
                outlines[action] = count
    for action in filled:
        assert filled[action] > outlines[action] * 1.15, ('选中图标没有明显填充',action,filled[action],outlines[action])


def verify_navigation_focus(hwnd):
    """鼠标选中只留底色。Tab 可以先聚焦密码库，再用空格激活；两种状态都没有矩形虚线。"""
    books, vault = (control(hwnd, i) for i in (100, 101))
    dpi = user.GetDpiForWindow(hwnd)
    px = lambda n: (n * dpi + 48) // 96
    face = 210 | (231 << 8) | (218 << 16)

    def click(button):
        point = screen_point(px(60), px(22))
        for event, pressed in [(0x0201, 1), (0x0202, 0)]:
            assert user.PostMessageW(button, event, pressed, point)

    def key(button, code):
        for event in (0x0100, 0x0101):
            assert user.PostMessageW(button, event, code, 1)

    def appearance(button):
        dc = user.GetDC(button)
        try:
            # 顶边采样跨越连续物理像素，虚线的任一相位都会被检出。
            return (get_pixel(dc, px(5), px(22)) == face and
                    all(get_pixel(dc, x, px(3)) == face for x in range(px(28), px(46))))
        finally:
            user.ReleaseDC(button, dc)

    click(books)
    wait('鼠标选中无边框', lambda: appearance(books))
    key(books, 9)
    wait('Tab 移到密码库按钮', lambda: send(vault, 0x00f2, 0, 0) & 8)
    key(vault, 32)
    wait('空格激活后保留相同选中底色', lambda: appearance(vault))
    click(vault)
    wait('再次点选外观稳定', lambda: appearance(vault))


def verify_folder_clicks(hwnd):
    """通过原生列表的鼠标、键盘输入检查目录导航期间每个底部按钮的可见性和列表高度。"""
    items, folders = control(hwnd, 105), control(hwnd, 104)
    actions = (110, 111, 112, 113, 116)  # 编辑、回收、上移、下移、打开目录
    height = send(items, 0x01A1, 0, 0)
    original = rect(items)

    def visible_actions():
        return tuple(action for action in actions if user.IsWindowVisible(control(hwnd, action)))

    def click(row, double=False):
        point = screen_point(12, row * height + height // 2)
        send(items, 0x0203 if double else 0x0201, 1, point)
        send(items, 0x0202, 0, point)

    def return_to_root():
        assert send(folders, 0x0186, 0, 0) == 0
        send(hwnd, 0x111, (1 << 16) | 104, folders)
        assert rect(items) == original and not visible_actions()

    # 合成库第二行是空目录。第一次松开即可见选中行，但列表和底部操作均须保持原样。
    click(1)
    assert send(items, 0x0188, 0, 0) == 1
    assert not visible_actions() and rect(items) == original, '双击首击提前显示了目录工具栏'
    click(1, double=True)
    assert send(folders, 0x0188, 0, 0) == 1 and send(items, 0x018B, 0, 0) == 0
    time.sleep(user.GetDoubleClickTime() / 1000 + .05)
    assert not visible_actions(), '进入空目录后显示了上一级的操作'
    return_to_root()

    # 只有一次点击时，原本隐藏的工具栏应出现，且列表为它腾出空间。
    click(1)
    wait('单击目录显示工具栏', lambda: visible_actions() == actions)
    assert rect(items)[3] < original[3]
    return_to_root()

    # 从书签切换到目录时，已显示的按钮在等待期间保持原位。
    click(0)
    assert visible_actions() == actions[:-1]
    edit_bounds = rect(control(hwnd, 110))
    click(1)
    assert visible_actions() == actions[:-1] and rect(control(hwnd, 110)) == edit_bounds
    wait('单击目录显示完整工具栏', lambda: visible_actions() == actions)
    return_to_root()

    # 键盘选择直接显示目录操作；鼠标选择后若搜索已过滤掉目录，旧计时器不可恢复操作。
    click(0)
    send(items, 0x0100, 0x28, 1)  # VK_DOWN
    assert send(items, 0x0188, 0, 0) == 1 and visible_actions() == actions
    return_to_root()
    click(1)
    set_text(control(hwnd, 103), 'no such entry')
    time.sleep(user.GetDoubleClickTime() / 1000 + .05)
    assert not visible_actions()
    set_text(control(hwnd, 103), '')


def verify_list_icons(hwnd, list_id, icon_x, second_indent=0):
    """鼠标选第一行，再用方向键选第二行；新行填实、旧行恢复线框。"""
    listing = control(hwnd, list_id)
    dpi = user.GetDpiForWindow(listing)
    radius = (11 * dpi + 48) // 96
    height = send(listing, 0x01A1, 0, 0)  # LB_GETITEMHEIGHT
    assert height > 0 and send(listing, 0x018E, 0, 0) == 0

    def ink(row):
        # 工具栏下的第一个子目录按层级缩进，取图标自身的像素区域。
        x = ((icon_x + (second_indent if row == 1 else 0)) * dpi + 48) // 96
        y = row * height + height // 2
        return icon_ink(listing, x-radius, y-radius, x+radius, y+radius)[0]

    def plain_selection(row):
        # 在标题右边、选中底色的平直上沿检查旧的虚线位置，同时核对左侧底色。
        px = lambda n: (n * dpi + 48) // 96
        selected = 218 | (235 << 8) | (225 << 16)
        dc = user.GetDC(listing)
        try:
            return (get_pixel(dc, px(5), row * height + height // 2) == selected
                    and all(get_pixel(dc, x, row * height + px(4)) == selected
                            for x in range(px(29), px(47))))
        finally:
            user.ReleaseDC(listing, dc)

    point = screen_point((icon_x * dpi + 48) // 96, height // 2)
    assert user.PostMessageW(listing, 0x0201, 1, point)
    assert user.PostMessageW(listing, 0x0202, 0, point)
    wait('鼠标选中首行', lambda: send(listing, 0x0188, 0, 0) == 0)
    wait('列表鼠标选中无焦点线', lambda: plain_selection(0))
    first_filled, second_outline = ink(0), ink(1)
    assert user.PostMessageW(listing, 0x0100, 0x28, 1)  # VK_DOWN
    assert user.PostMessageW(listing, 0x0101, 0x28, 1)
    wait('方向键选中下一行', lambda: send(listing, 0x0188, 0, 0) == 1)
    wait('方向键只切换选中底色', lambda: plain_selection(1))
    first_outline, second_filled = ink(0), ink(1)
    for outline, filled in [(first_outline, first_filled), (second_outline, second_filled)]:
        assert 0 < outline < filled / 1.15, ('列表图标未切换实心与线框', list_id, outline, filled)


def verify_sync_view(hwnd):
    """解锁后六个操作分别占据自己的区域，未解锁时配对和数据保护入口均不可见。"""
    command(hwnd, 102)
    if not user.IsWindowVisible(control(hwnd, 102)):
        assert not any(user.IsWindowVisible(control(hwnd, i)) for i in (124, 128, 129, 132, 136))
        return
    wait('连接与备份页', lambda: user.IsWindowVisible(control(hwnd, 132)))
    buttons = [control(hwnd, i) for i in (117, 124, 128, 129, 132, 136)]
    actions = [rect(button) for button in buttons]
    left, top, right, bottom = rect(hwnd)
    for index, (x, y, r, b) in enumerate(actions):
        assert left < x < r < right and top < y < b < bottom
        for ax, ay, ar, ab in actions[:index]:
            assert r <= ax or ar <= x or b <= ay or ab <= y
    connect, edge, chrome, firefox, backup, recovery = actions
    assert connect[3] < edge[1] < edge[3] < chrome[1] < chrome[3] < firefox[1]
    assert firefox[3] < backup[1] == recovery[1] and backup[2] < recovery[0]
    assert all(user.IsWindowVisible(button) for button in buttons)
    user.GetNextDlgTabItem.argtypes, user.GetNextDlgTabItem.restype = [w.HWND, w.HWND, w.BOOL], w.HWND
    enabled = [button for button in buttons if user.IsWindowEnabled(button)]
    assert all(user.GetNextDlgTabItem(hwnd, before, False) == after for before, after in zip(enabled, enabled[1:]))


def verify_main_frame(hwnd):
    """检查自定义客户区与系统按钮的边界，以及双击拖动区后的工作区和还原尺寸。"""
    left, top, right, bottom = original = rect(hwnd)
    origin = w.POINT()
    assert user.ClientToScreen(hwnd, c.byref(origin))
    assert (origin.x, origin.y) == (left, top), '顶部仍有独立标题栏'
    dpi = user.GetDpiForWindow(hwnd)
    verify_activation_edges(hwnd)
    close_bounds = rect(control(hwnd, 0xf060))
    assert close_bounds[1:3] == (top, right), '关闭按钮应贴齐窗口右上角'
    assert close_bounds[3] - top == (32*dpi + 48)//96

    def hit(x, y):
        return send(hwnd, 0x0084, 0, (x & 0xffff) | ((y & 0xffff) << 16))

    cx, cy = (left + right) // 2, (top + bottom) // 2
    for x, y, expected in [(left+1, top+1, 13), (right-2, top+1, 14), (left+1, bottom-2, 16),
                           (right-2, bottom-2, 17), (cx, top+1, 12), (cx, bottom-2, 15),
                           (left+1, cy, 10), (right-2, cy, 11)]:
        assert hit(x, y) == expected, '窗口缩放命中位置不正确'
    logo = (left + 44 * dpi // 96, top + 38 * dpi // 96)
    assert hit(*logo) == 2, '侧栏标识应可拖动'
    buttons = {hit(x, top + 16 * dpi // 96) for x in range(right - 180 * dpi // 96, right, 4)}
    assert {8, 9, 20} <= buttons, f'窗口按钮未全部命中：{buttons}'
    nav = rect(control(hwnd, 100))
    assert hit((nav[0]+nav[2])//2, (nav[1]+nav[3])//2) == 1, '导航按钮被拖动区覆盖'
    send(hwnd, 0x00a3, 2, (logo[0] & 0xffff) | ((logo[1] & 0xffff) << 16))
    wait('双击最大化', lambda: user.IsZoomed(hwnd))
    monitor = MonitorInfo()
    monitor.size = c.sizeof(monitor)
    assert user.GetMonitorInfoW(user.MonitorFromWindow(hwnd, 2), c.byref(monitor))
    work = monitor.work
    assert rect(hwnd) == (work.left, work.top, work.right, work.bottom), '最大化应贴合工作区'
    verify_activation_edges(hwnd)
    verify_landing(hwnd, False)
    assert hit(work.right-1, work.top) == 20, '最大化时屏幕右上角应直接命中关闭按钮'
    click_caption(hwnd, 0xf030, 9)
    wait('还原窗口及标题按钮', lambda: rect(hwnd) == original and rect(control(hwnd, 0xf060)) == close_bounds)
    click_caption(hwnd, 0xf060, 20, inside=False)
    click_caption(hwnd, 0xf020, 8)
    wait('最小化按钮', lambda: user.IsIconic(hwnd))
    send(hwnd, 0x0112, 0xf120, 0)
    wait('从任务栏还原', lambda: not user.IsIconic(hwnd) and rect(hwnd) == original)


class Fixture:
    """通过同一个有效 v1 远端空间发布连续修订，删除保留父修订链。"""
    def __init__(self, path, kind):
        self.path = path
        self.kind = kind
        self.key = os.urandom(32)
        self.recovery_key = os.urandom(32)
        self.device = str(uuid.uuid4())
        self.revisions = []
        space = str(uuid.uuid4())
        self.prefix = f'PBsync|1|{space}|1|'.encode()
        salt = os.urandom(32)
        wrapping = hashlib.pbkdf2_hmac('sha256', password.encode(), salt, 600000, 32)
        self.header = dict(format=1, spaceID=space, iterations=600000, keyEpoch=1,
                           salt=base64.b64encode(salt).decode(),
                           passwordSlot=self.seal(wrapping, self.key, b'password'),
                           recoverySlot=self.seal(self.recovery_key, self.key, b'recovery'))
        self.path.parent.mkdir(parents=True)
        for i in range(24):
            item = self.add(f'Example {i}')['item']
            if kind == 'bookmarks' and i == 1:
                item.update(kind='folder', urls=[])
            if kind == 'vault' and i == 22:
                item.update(kind='note', title=note_title, notes=note_text)
        self.publish()

    def seal(self, key, data, purpose):
        nonce = os.urandom(12)
        return base64.b64encode(nonce + AESGCM(key).encrypt(nonce, data, self.prefix + purpose)).decode()

    def add(self, title):
        item = dict(id=str(uuid.uuid4()), kind='bookmark' if self.kind == 'bookmarks' else 'login',
                    title=title, order=len(self.revisions), urls=['https://example.invalid/'],
                    fields={}, tags=[], sourceData={}, attachments=[], notes='')
        self.revise(item)
        return self.revisions[-1]

    def revise(self, item, parent=None):
        self.revisions.append(dict(item=item, id=str(uuid.uuid4()), deviceID=self.device, deleted=bool(parent),
                                   parents=[parent] if parent else [],
                                   time=dict(milliseconds=1000 + len(self.revisions), counter=0)))

    def publish(self):
        state = dict(kind=self.kind, generation=1, retired=False, name='QA', revisions=self.revisions)
        envelope = dict(header=self.header, sealedState=self.seal(self.key, json.dumps(state).encode(), b'state'))
        staged = self.path.with_suffix('.tmp')
        staged.write_text(json.dumps(envelope), encoding='utf-8')
        staged.replace(self.path)


class PausableHandler(Handler):
    """仅测试时挂起目录查询，确定性验证网络等待期间的编辑和提示窗。"""
    protocol_version = 'HTTP/1.0'

    def do_PROPFIND(self):
        self.server.listing.set()
        if self.server.resume.wait(10):
            super().do_PROPFIND()
        else:
            self.send(503)

    def do_PUT(self):
        if self.server.reject_upload.is_set():
            self.body()
            self.send(503)
        else:
            super().do_PUT()


def open_stable_form(owner, pid, button_id, title, *, require_pixels=False):
    """实点按钮、按 Esc 取消并重开表单，连续采样弹窗外的宿主底色和列表，不读取输入内容。"""
    left, top, right, bottom = rect(owner)
    points = [(left + 55, bottom - 70), (right - 55, top + 128), (left, (top + bottom) // 2)]
    items = control(owner, 105)
    if user.IsWindowVisible(items):
        x, y, _, _ = rect(items)
        points.append((x + 26, y + send(items, 0x01a1, 0, 0) // 2))
    user.WindowFromPoint.argtypes, user.WindowFromPoint.restype = [w.POINT], w.HWND
    user.GetAncestor.argtypes, user.GetAncestor.restype = [w.HWND, w.UINT], w.HWND
    dc = user.GetDC(None)

    def sample(x, y):
        if user.GetAncestor(user.WindowFromPoint(w.POINT(x, y)), 2) == owner:
            color = get_pixel(dc, x, y)
            if color != 0xffffffff:
                return color
        return None

    def check_transition(baseline):
        deadline = time.monotonic() + .25
        observed = False
        while baseline and time.monotonic() < deadline:
            for point, original in baseline.items():
                color = sample(*point)
                if color is not None:
                    observed = True
                assert color is None or color == original, (title, '弹窗外的背景发生变化', point, original, color)
        if require_pixels:
            assert observed, '桌面必须显示宿主的采样区域才能验收闪烁'

    try:
        baseline = {p: color for p in points if (color := sample(*p)) is not None}
        button = control(owner, button_id)
        local = screen_point(10, 10)
        for cancel in (True, False):
            assert user.PostMessageW(button, 0x0201, 1, local)
            assert user.PostMessageW(button, 0x0202, 0, local)
            check_transition(baseline)
            form = wait(title, lambda: find(pid, 'PBsyncForm'))
            verify_form(owner, form, title)
            if not cancel:
                return form
            assert user.PostMessageW(control(form, 500), 0x0100, 0x1b, 1)
            check_transition(baseline)
            wait('Esc 关闭表单并恢复宿主', lambda: not user.IsWindow(form) and user.IsWindowEnabled(owner))
    finally:
        user.ReleaseDC(None, dc)


def verify_trash(pid, hwnd, count, obs, recovery_key):
    """在临时保险库验证取消、确认、恢复，以及锁定期间作废的删除确认。"""
    items = control(hwnd, 105)
    set_text(control(hwnd, 103), 'Example 7')
    wait('选出待删除的唯一条目', lambda: count() == 1)

    def select_target():
        assert send(items, 0x0186, 0, 0) == 0
        send(hwnd, 0x111, (1 << 16) | 105, items)

    def open_confirmation():
        select_target()
        command(hwnd, 111)
        dialog = wait('删除确认框', lambda: find(pid, 'PBsyncForm'))
        verify_form(hwnd, dialog, '移到回收站', body_control=710)
        assert not control(dialog, 500), '删除说明不可编辑'
        return dialog

    for dismiss in ('escape', 'close', 'cancel'):
        dialog = open_confirmation()
        if dismiss == 'escape':
            assert user.PostMessageW(control(dialog, 1), 0x0100, 0x1b, 1)
        elif dismiss == 'close':
            click_caption(dialog, 0xf060, 20)
        else:
            send(control(dialog, 2), 0x00f5, 0, 0)
        wait('取消后返回原条目', lambda: user.IsWindowEnabled(hwnd) and not user.IsWindow(dialog))
        assert count() == 1

    dialog = open_confirmation()
    send(control(dialog, 1), 0x00f5, 0, 0)
    wait('条目移出当前列表', lambda: not user.IsWindow(dialog) and count() == 0 and not obs(3))
    command(hwnd, 108)
    wait('回收站中出现相同条目', lambda: count() == 1)
    select_target()
    command(hwnd, 114)
    wait('条目移出回收站', lambda: count() == 0 and not obs(3))
    command(hwnd, 108)
    wait('原列表恢复条目', lambda: count() == 1)

    dialog = open_confirmation()
    # 只向本次测试的主窗口发送会话锁定通知；重新解锁后条目仍在原列表。
    send(hwnd, 0x02b1, 7, 0)
    wait('锁定自动关闭确认框', lambda: not user.IsWindow(dialog) and user.IsWindowEnabled(hwnd))
    verify_landing(hwnd, True)
    unlock = open_stable_form(hwnd, pid, 106, '解锁保险库')
    # 同一个凭据框分别接收主密码和合成库的恢复密钥。
    set_text(control(unlock, 500), base64.b64encode(recovery_key).decode() if recovery_key else password)
    command(unlock, 1)
    wait('恢复已解锁列表', lambda: count() > 0 and not obs(3))
    set_text(control(hwnd, 103), 'Example 7')
    assert count() == 1


def check(exe, root, service, kind):
    fixture = Fixture(root / 'remote/dav' / kind / 'space.pbsync', kind)
    env = dict(os.environ, LOCALAPPDATA=str(root / kind))
    app = subprocess.Popen([exe], env=env)
    try:
        hwnd = wait('主窗口', lambda: find(app.pid, 'PBsyncMainWindow'))
        title = c.create_unicode_buffer(128)
        user.GetWindowTextW(hwnd, title, len(title))
        assert title.value == 'PBsync'
        app_icon = user.GetClassLongPtrW(hwnd, -14)
        assert app_icon and app_icon != user.LoadIconW(None, 32512), '系统窗口应使用应用锁图标'
        if kind == 'bookmarks':
            verify_main_frame(hwnd)
            verify_tab_transition(hwnd)
            verify_navigation(hwnd)
            verify_navigation_focus(hwnd)
            verify_sync_view(hwnd)
            command(hwnd,100)
            wait('返回收藏夹入口', lambda:user.IsWindowVisible(control(hwnd,106)))
        verify_landing(hwnd, False)
        obs = lambda metric, row=0: send(hwnd, 0x8012, metric, row)
        page = 100 if kind == 'bookmarks' else 101
        command(hwnd, page)
        command(hwnd, 106)
        form = wait('连接表单', lambda: find(app.pid, 'PBsyncForm'))
        verify_form(hwnd, form, '连接收藏夹' if kind == 'bookmarks' else '连接密码库')
        for i, value in enumerate([f'http://127.0.0.1:{service.server_port}/dav/{kind}/', 'qa', password, password]):
            set_text(control(form, 500 + i), value)
        command(form, 1)
        items = control(hwnd, 105)
        count = lambda: send(items, 0x018B, 0, 0)
        wait('连接合成空间', lambda: count() == 24 and not obs(3))
        # 两个空间都应保留列表、选区和明暗。错误主密码在本地拒绝，不应发起系统身份验证。
        selection = send(items, 0x0188, 0, 0)
        hello = open_stable_form(hwnd, app.pid, 125, '启用 Windows Hello')
        assert not control(hello, 600), '启用 Hello 需要当前空间的主密码'
        set_text(control(hello, 500), 'incorrect-synthetic-master')
        command(hello, 1)
        wait('错误主密码后返回原列表', lambda: not user.IsWindow(hello) and not obs(3) and user.IsWindowEnabled(control(hwnd, 125)))
        label = c.create_unicode_buffer(64)
        send(control(hwnd, 125), 0x000D, len(label), c.addressof(label))
        assert label.value == '启用 Windows Hello' and count() == 24 and send(items, 0x0188, 0, 0) == selection
        if kind == 'bookmarks':
            verify_folder_clicks(hwnd)
        verify_sync_view(hwnd)
        cycle = obs(2)
        command(hwnd,119 if kind == 'bookmarks' else 120)
        wait('从对应连接卡同步', lambda: obs(2)>cycle)
        command(hwnd,page)
        wait('从同步页返回列表', lambda:count() == 24)
        verify_list_icons(hwnd, 105, 27)
        if kind == 'bookmarks':
            verify_list_icons(hwnd, 104, 31, second_indent=13)
            folders = control(hwnd, 104)
            assert user.PostMessageW(folders, 0x0100, 0x26, 1)  # VK_UP 返回默认的收藏夹栏
            assert user.PostMessageW(folders, 0x0101, 0x26, 1)
            wait('返回收藏夹栏', lambda: count() == 24)
        caption_bottom = rect(control(hwnd, 0xf060))[3]
        dpi = user.GetDpiForWindow(hwnd)
        assert all(rect(control(hwnd, action))[1] >= caption_bottom + (16*dpi+48)//96 for action in (103, 106, 107)), '搜索与编辑操作离窗口控制区过近'
        assert rect(control(hwnd, 108))[1] >= rect(control(hwnd, 107))[3] + (8*dpi+48)//96 - 1, '两行工具按钮缺少间距'
        if kind == 'bookmarks':
            if os.environ.get('PBSYNC_QA_SCREENSHOT_DIR'):
                assert send(hwnd, 0x8011, 0, 0), '合成收藏夹预览写入失败'
            command(hwnd, 126)
            tools = wait('打开网页工具', lambda: find(app.pid, 'PBsyncForm'))
            command(tools, 1)
            def message_dialog():
                window = find(app.pid, 'PBsyncForm')
                return window if window and control(window, 710) else None
            notice = wait('未选择网址的提示', message_dialog)
            verify_form(hwnd, notice, '操作提示', 710, single_button=True)
            command(notice, 1)
            wait('提示关闭后恢复主窗口', lambda: not user.IsWindow(notice) and user.IsWindowEnabled(hwnd))
        else:
            # 只读条目使用同一弹窗；超长标题和备注均须完整保留在可滚动正文中。
            set_text(control(hwnd, 103), 'Example 22')
            wait('过滤到只读备注', lambda: count() == 1)
            command(hwnd, 123)
            detail = wait('打开只读详情', lambda: find(app.pid, 'PBsyncForm'))
            verify_form(hwnd, detail, '条目详情', single_button=True)
            expected = note_title + '\r\n\r\n' + note_text
            text = c.create_unicode_buffer(len(expected) + 2)
            send(control(detail, 500), 0x000d, len(text), c.addressof(text))
            assert text.value == expected, '长标题或备注被截断'
            command(detail, 1)
            wait('详情关闭后恢复主窗口', lambda: not user.IsWindow(detail) and user.IsWindowEnabled(hwnd))
            set_text(control(hwnd, 103), '')

        def poll():
            cycle = obs(2)
            send(hwnd, 0x0113, 1, 0)
            wait('后台同步完成', lambda: obs(2) > cycle)

        # 内容页和另一个未连接的空页都不应因无变化同步而重排、重绘。
        for target in [page, 201 - page]:
            command(hwnd, target)
            wait('页面切换', lambda: bool(user.GetWindowLongW(items, -16) & 0x10000000) == (target == page))
            user.UpdateWindow(hwnd)
            before = (obs(0), obs(1))
            poll()
            assert (obs(0), obs(1)) == before, ('无增量却刷新', kind, target, before, obs(0), obs(1))
        command(hwnd, page)
        wait('返回列表', lambda: count() == 24)
        # 重复打开后关闭或按 Esc 都应丢弃输入，恢复可操作的列表。
        new_title = '新增收藏' if kind == 'bookmarks' else '新增密码'
        command(hwnd, 106)
        if kind == 'bookmarks':
            form = wait(new_title, lambda: find(app.pid, 'PBsyncForm'))
            verify_form(hwnd, form, new_title)
            set_text(control(form, 500), 'Discarded title')
            click_caption(form, 0xf060, 20, inside=False)
            assert send(form, 0x8013, 0, 0) == 0 and not user.IsWindowEnabled(hwnd)
            click_caption(form, 0xf060, 20)
            wait('关闭后恢复列表', lambda: user.IsWindowEnabled(hwnd) and not user.IsWindow(form))
            command(hwnd, 109)
            form = wait('目录表单', lambda: find(app.pid, 'PBsyncForm'))
            verify_form(hwnd, form, '新建目录')
            assert user.PostMessageW(control(form, 500), 0x0100, 0x1b, 1)
            wait('Esc 取消', lambda: user.IsWindowEnabled(hwnd) and not user.IsWindow(form))
        else:
            wait('新增密码在详情栏',lambda:user.IsWindowVisible(control(hwnd,180)))
            set_text(control(hwnd,180),'Discarded title')
            command(hwnd,187)
            wait('取消后恢复列表',lambda:not user.IsWindowVisible(control(hwnd,180)))
        assert count() == 24
        send(items, 0x0186, 8, 0)
        send(hwnd, 0x111, (1 << 16) | 105, items)
        command(hwnd, 110)
        if kind == 'bookmarks':
            form = wait('编辑表单', lambda: find(app.pid, 'PBsyncForm'))
            verify_form(hwnd, form, '编辑收藏')
            assert user.PostMessageW(form, 0x0112, 0xf060, 0)
            wait('系统关闭编辑表单', lambda: user.IsWindowEnabled(hwnd) and not user.IsWindow(form))
        else:
            wait('编辑密码在详情栏',lambda:user.IsWindowVisible(control(hwnd,180)))
            command(hwnd,187)
            wait('关闭密码草稿',lambda:not user.IsWindowVisible(control(hwnd,180)))
        send(items, 0x0197, 5, 0)
        anchor = send(items, 0x018E, 0, 0)

        # 同一视图按 ID 增删。正常动画的位移方向相反，系统关闭动画时立即交付最终行。
        animations = w.BOOL()
        user.SystemParametersInfoW(0x1042, 0, c.byref(animations), 0)
        delta = fixture.add('Delta')
        fixture.publish()
        poll()
        assert count() == 25
        if animations.value:
            assert obs(4, 24) > 0, '新增行应从右侧移入'
        wait('移入结束', lambda: obs(4, 24) == 0)
        fixture.revise(delta['item'], delta['id'])
        fixture.publish()
        poll()
        if animations.value:
            wait('删除行向左移出', lambda: obs(4, 24) < 0)
        wait('删除行已收起', lambda: count() == 24)
        assert send(items, 0x0188, 0, 0) == 8 and send(items, 0x018E, 0, 0) == anchor

        # 故意让网络停在 PROPFIND；此时搜索、新增和保存仍能响应。
        # 同步已读取新远端快照，随后上传失败也必须显示已落盘的远端新增。
        fixture.add('Second remote edit')
        fixture.publish()
        service.reject_upload.set()
        service.resume.clear()
        service.listing.clear()
        send(hwnd, 0x0113, 1, 0)
        assert service.listing.wait(3)
        set_text(control(hwnd, 103), '  example 23  ')
        assert count() == 1
        set_text(control(hwnd, 103), 'no such entry')
        assert count() == 0 and not user.GetWindowLongW(items, -16) & 0x10000000
        set_text(control(hwnd, 103), '')
        # 主窗口部分移出工作区时，模态窗第一次可见就应位于同一屏幕的可用区域。
        work = w.RECT()
        assert user.SystemParametersInfoW(0x0030, 0, c.byref(work), 0)
        owner = rect(hwnd)
        user.MoveWindow(hwnd, work.right - 280, work.bottom - 200, owner[2]-owner[0], owner[3]-owner[1], True)
        command(hwnd, 106)
        if kind == 'bookmarks':
            form = wait('网络等待时打开新增窗口', lambda: find(app.pid, 'PBsyncForm'))
            verify_form(hwnd, form, new_title)
            first=control(form,500)
            url=control(form,501)
        else:
            wait('网络等待时新增密码',lambda:user.IsWindowVisible(control(hwnd,180)))
            first=control(hwnd,180)
            url=control(hwnd,181)
        set_text(first,'Local edit')
        set_text(url,'https://local.invalid/')
        assert user.PostMessageW(first,0x0100,0x0d,1), '回车应提交默认保存操作'
        wait('网络等待时保存条目', lambda: count() == 25 and user.IsWindowEnabled(hwnd))
        service.resume.set()
        wait('上传失败但远端新增已显示', lambda: not obs(3) and count() == 26)
        user.UpdateWindow(hwnd)
        before = obs(0), obs(1)
        poll()
        assert (obs(0), obs(1)) == before, '相同上传失败不应反复刷新窗口'
        service.reject_upload.clear()
        poll()
        assert list(fixture.path.parent.glob('*.pbop')), '本机编辑未上传'
        # 偏屏定位验收已完成，把宿主移回原位以观察解锁时实际呈现的背景。
        assert user.MoveWindow(hwnd, owner[0], owner[1], owner[2]-owner[0], owner[3]-owner[1], True)
        verify_trash(app.pid, hwnd, count, obs, fixture.recovery_key if kind == 'vault' else None)
        # 键盘和辅助功能调用同一原生关闭按钮，最终应走应用既有的安全退出路径。
        send(control(hwnd, 0xf060), 0x00f5, 0, 0)
        assert app.wait(5) == 0
        print(f'{kind}: silent sync, frameless forms, first-show bounds, trash cancel/confirm/restore and lock passed', flush=True)
    finally:
        service.resume.set()
        service.reject_upload.clear()
        if hwnd := find(app.pid, 'PBsyncMainWindow'):
            user.PostMessageW(hwnd, 0x0010, 0, 0)
        try:
            app.wait(3)
        except subprocess.TimeoutExpired:
            app.terminate()
        app.wait(5)


if __name__ == '__main__':
    exe = ROOT / 'build/windows/WindowCheck.exe'
    with tempfile.TemporaryDirectory() as directory:
        root = Path(directory)
        with StorageServer(('127.0.0.1', 0), root / 'remote', 'qa', password, password) as server:
            server.RequestHandlerClass = PausableHandler
            server.resume, server.listing = threading.Event(), threading.Event()
            server.reject_upload = threading.Event()
            server.resume.set()
            threading.Thread(target=server.serve_forever, daemon=True).start()
            try:
                for kind in ('bookmarks', 'vault'):
                    check(exe, root, server, kind)
            finally:
                server.shutdown()
