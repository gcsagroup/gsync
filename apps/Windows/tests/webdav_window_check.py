"""驱动原生 WebDAV EXE 和真实弹出菜单。测试仅使用临时数据，默认只在回环监听。"""
import argparse
import base64
import ctypes as c
from ctypes import wintypes as w
import hashlib
import http.client
from pathlib import Path
import socket
import secrets
import subprocess
import tempfile
import time
from window_corners_check import check_window_corners

ROOT = Path(__file__).resolve().parents[3]
user = c.windll.user32
user.SetThreadDpiAwarenessContext(c.c_void_p(-4))
user.SendMessageW.argtypes = [w.HWND, w.UINT, w.WPARAM, w.LPARAM]
user.SendMessageW.restype = w.LPARAM
user.PostMessageW.argtypes = user.SendMessageW.argtypes
user.GetDlgItem.argtypes = [w.HWND, c.c_int]
user.GetDlgItem.restype = w.HWND
user.FindWindowExW.argtypes = [w.HWND, w.HWND, w.LPCWSTR, w.LPCWSTR]
user.FindWindowExW.restype = w.HWND
user.GetMenuItemID.argtypes = [w.HMENU, c.c_int]
user.GetMenuItemCount.argtypes = [w.HMENU]
user.GetMenuState.argtypes = [w.HMENU, w.UINT, w.UINT]
send, control = user.SendMessageW, user.GetDlgItem
AUTH = 'Basic ' + base64.b64encode(b'aaaa:window-test-only').decode()
TRAY = 0x8000 + 40


def wait(label, check):
    until = time.monotonic() + 7
    while time.monotonic() < until:
        value = check()
        if value:
            return value
        time.sleep(.025)
    raise AssertionError(label)


def window(pid, cls):
    """按进程和窗口类查找，托盘状态下主窗口仍然存在。"""
    hwnd = None
    while hwnd := user.FindWindowExW(None, hwnd, cls, None):
        owner = w.DWORD()
        user.GetWindowThreadProcessId(hwnd, c.byref(owner))
        if owner.value == pid:
            return hwnd
    return None


def read(hwnd, field):
    edit = control(hwnd, field)
    buf = c.create_unicode_buffer(1024)
    send(edit, 0x0d, len(buf), c.addressof(buf))
    return buf.value


def write(hwnd, field, value):
    buf = c.create_unicode_buffer(value)
    assert send(control(hwnd, field), 0x0c, 0, c.addressof(buf))


def focused_control(hwnd):
    """读取被测 UI 线程的焦点，不把测试线程连接到用户的输入队列。"""
    class ThreadInfo(c.Structure):
        _fields_ = [('size', w.DWORD), ('flags', w.DWORD), ('active', w.HWND), ('focus', w.HWND),
                    ('capture', w.HWND), ('menu', w.HWND), ('move', w.HWND), ('caret', w.HWND), ('bounds', w.RECT)]
    info = ThreadInfo()
    info.size = c.sizeof(info)
    assert user.GetGUIThreadInfo(user.GetWindowThreadProcessId(hwnd, None), c.byref(info))
    return info.focus


def click(hwnd, field):
    assert user.PostMessageW(control(hwnd, field), 0xf5, 0, 0)


def check_directory_picker(pid, hwnd):
    """目录选择期间由系统禁用宿主，取消后保留原目录与可操作状态。"""
    previous = read(hwnd, 305)
    click(hwnd, 308)
    picker = wait('打开目录选择器', lambda: window(pid, '#32770'))
    assert not user.IsWindowEnabled(hwnd) and not control(hwnd, 741), '选目录时不应遮暗整个窗体'
    assert user.PostMessageW(picker, 0x0111, 2, 0)
    wait('取消目录选择', lambda: not user.IsWindow(picker) and user.IsWindowEnabled(hwnd))
    assert read(hwnd, 305) == previous


def verify_icon(icon, running):
    """读取托盘共用图标的实际位图，检查状态色，以及三角形和方块各自特有的像素。"""
    class IconInfo(c.Structure):
        _fields_ = [('is_icon', w.BOOL), ('x', w.DWORD), ('y', w.DWORD), ('mask', w.HBITMAP), ('color', w.HBITMAP)]

    gdi = c.windll.gdi32
    user.GetIconInfo.argtypes = [w.HICON, c.POINTER(IconInfo)]
    gdi.CreateCompatibleDC.restype = w.HDC
    gdi.SelectObject.argtypes = [w.HDC, w.HANDLE]
    gdi.SelectObject.restype = w.HANDLE
    gdi.GetPixel.argtypes = [w.HDC, c.c_int, c.c_int]
    gdi.DeleteDC.argtypes = [w.HDC]
    gdi.DeleteObject.argtypes = [w.HANDLE]
    info = IconInfo()
    assert user.GetIconInfo(icon, c.byref(info))
    dc = gdi.CreateCompatibleDC(None)
    previous = gdi.SelectObject(dc, info.color)
    try:
        background = gdi.GetPixel(dc, 16, 5)
        assert background == (0x5c6e00 if running else 0x676453)
        assert gdi.GetPixel(dc, 15, 16) == 0xffffff
        assert gdi.GetPixel(dc, 20, 11) == (background if running else 0xffffff)
    finally:
        gdi.SelectObject(dc, previous)
        gdi.DeleteDC(dc)
        for bitmap in (info.mask, info.color):
            gdi.DeleteObject(bitmap)


def request(port, method, path, body=None, auth=AUTH, *, host='127.0.0.1', **headers):
    with_connection = http.client.HTTPConnection(host, port, timeout=4)
    try:
        with_connection.request(method, path, body, {'Authorization': auth, **headers})
        response = with_connection.getresponse()
        return response.status, response.read()
    finally:
        with_connection.close()


def check_browser_download(port, path, expected):
    """浏览器须能在未登录和密码错误时显示认证提示，登录成功才收到二进制文件。"""
    for headers in ({}, {'Authorization': 'Basic wrong'}, {'Authorization': AUTH}):
        connection = http.client.HTTPConnection('127.0.0.1', port, timeout=4)
        try:
            connection.request('GET', path, headers=headers)
            response = connection.getresponse()
            if headers.get('Authorization') == AUTH:
                assert response.status == 200 and response.headers.get_content_type() == 'application/octet-stream'
                assert response.read() == expected
            else:
                assert response.status == 401 and response.getheader('WWW-Authenticate') == 'Basic realm="PB Sync"'
                assert response.getheader('Content-Type', '').split(';')[0] == 'text/plain' and response.read() == b''
        finally:
            connection.close()


def check_fixture_wrapper(root):
    """显式运行测试命令时可读取已有清单，启动脚本结束后原生服务应释放监听端口。"""
    script = ROOT / 'apps/Windows/tests/fixture-dav.ps1'
    root.mkdir(parents=True, exist_ok=True)
    (root / 'manifest.pbv').write_bytes(b'existing-fixture')
    with socket.socket() as reserved:
        reserved.bind(('127.0.0.1', 0))
        port = reserved.getsockname()[1]
    auth = 'Basic ' + base64.b64encode(b'qa:SYNTHETIC-webdav-secret').decode()
    proc = subprocess.Popen(['powershell.exe', '-NoProfile', '-File', str(script), '-Seed', str(root), '-Port', str(port)],
                            creationflags=subprocess.CREATE_NO_WINDOW)
    def ready():
        assert proc.poll() is None, '旧测试命令未能启动服务'
        try:
            return request(port, 'GET', '/dav/manifest.pbv', auth=auth) == (200, b'existing-fixture')
        except OSError:
            return False
    try:
        wait('兼容入口读取已有示例库', ready)
    finally:
        if proc.poll() is None:
            proc.terminate()
        proc.wait(5)
    def closed():
        with socket.socket() as probe:
            return probe.connect_ex(('127.0.0.1', port)) != 0
    wait('兼容入口释放监听端口', closed)
    print('Legacy fixture: authenticated read and native service cleanup passed.')


def tray_command(pid, hwnd, action, running):
    """向图标投递 Shell 的右键通知，在实际菜单中用方向键定位并执行已启用的命令。"""
    point = w.POINT()
    user.GetCursorPos(c.byref(point))
    screen = (point.x & 0xffff) | ((point.y & 0xffff) << 16)
    assert user.PostMessageW(hwnd, TRAY, screen, (1 << 16) | 0x7b)
    popup = wait('通知区域右键菜单', lambda: window(pid, '#32768'))
    menu = wait('右键菜单句柄', lambda: send(popup, 0x01e1, 0, 0))  # MN_GETHMENU
    ids = [user.GetMenuItemID(menu, i) for i in range(user.GetMenuItemCount(menu))]
    for cmd in (401, 402, 403, 407, 406):
        assert cmd in ids
    # 托盘与窗口中的复制命令都面向 WebDAV 客户端连接。
    label = c.create_unicode_buffer(32)
    assert user.GetMenuStringW(w.HMENU(menu), 407, label, len(label), 0) and label.value == '复制默认目录地址'
    assert bool(user.GetMenuState(menu, 402, 0) & 3) == running
    assert all(bool(user.GetMenuState(menu, cmd, 0) & 3) != running for cmd in (403, 407))
    def highlighted():
        return next((cmd for cmd in ids if cmd > 0 and user.GetMenuState(menu, cmd, 0) & 0x80), None)
    for _ in ids:
        previous = highlighted()
        if previous == action:
            break
        assert user.PostMessageW(popup, 0x0100, 0x28, 1)
        wait('菜单移动到下一项', lambda: highlighted() != previous)
    assert highlighted() == action
    assert user.PostMessageW(popup, 0x0100, 0x0d, 1)
    wait('关闭右键菜单', lambda: not user.IsWindow(popup))


def address_list_window(combo):
    """取得该原生组合框自己的弹层，避免按类名误选其他进程的列表。"""
    class ComboInfo(c.Structure):
        _fields_ = [('size', w.DWORD), ('item', w.RECT), ('button', w.RECT), ('state', w.DWORD),
                    ('combo', w.HWND), ('edit', w.HWND), ('listing', w.HWND)]

    info = ComboInfo()
    info.size = c.sizeof(info)
    assert user.GetComboBoxInfo(combo, c.byref(info)) and info.listing
    return info.listing


def check_address_dropdown(hwnd, preview=None):
    """真实系统列表使用加高选项并与输入框等宽；方向键和回车仍可选择地址，退出后恢复原值。"""
    combo = control(hwnd, 303)
    original = send(combo, 0x0147, 0, 0)  # CB_GETCURSEL
    count = send(combo, 0x0146, 0, 0)
    assert count > 0 and original >= 0
    popup = address_list_window(combo)
    scale = user.GetDpiForWindow(hwnd) / 96
    try:
        send(combo, 0x014f, 1, 0)
        wait('展开监听地址列表', lambda: user.IsWindowVisible(popup))
        assert send(combo, 0x0154, 0, 0) >= round(38*scale)  # CB_GETITEMHEIGHT
        entry, listing = w.RECT(), w.RECT()
        # 外框与标签等宽，内部的原生组合框为抗锯齿圆角留有内边距。
        assert user.GetWindowRect(control(hwnd,330), c.byref(entry)) and user.GetWindowRect(popup, c.byref(listing))
        assert abs(entry.left-listing.left) <= 2 and abs(entry.right-listing.right) <= 2
        if preview:
            from PIL import ImageGrab
            user.RedrawWindow(popup, None, None, 0x0181)
            image = ImageGrab.grab(window=popup).convert('RGB')
            colors = {color: n for n, color in image.getcolors(image.width * image.height)}
            assert colors.get((222, 241, 235), 0) > 100, '选中项应使用主题浅绿色'
            image.save(preview)
        step = 1 if original < count-1 else -1
        if count > 1:
            send(combo, 0x0100, 0x28 if step==1 else 0x26, 1)
        send(combo, 0x0100, 0x0d, 1)
        wait('回车收起并选中地址', lambda: not user.IsWindowVisible(popup))
        assert send(combo, 0x0147, 0, 0) == (original+step if count>1 else original)
        send(combo, 0x014f, 1, 0)
        send(combo, 0x0100, 0x1b, 1)
        wait('Esc 收起列表', lambda: not user.IsWindowVisible(popup))
    finally:
        send(combo, 0x014f, 0, 0)
        send(combo, 0x014e, original, 0)
        send(hwnd, 0x0111, (1 << 16) | 303, combo)


def check_layout(hwnd):
    """在普通和宽窗口中检查两组表单的位置与可见范围，恢复原尺寸后再测试网络。"""
    def rect(window):
        bounds = w.RECT()
        assert user.GetWindowRect(window, c.byref(bounds))
        return bounds

    dpi = user.GetDpiForWindow(hwnd)
    original = rect(hwnd)
    gdi = c.windll.gdi32
    user.GetDC.argtypes, user.GetDC.restype = [w.HWND], w.HDC
    user.ReleaseDC.argtypes = [w.HWND, w.HDC]
    gdi.SelectObject.argtypes, gdi.SelectObject.restype = [w.HDC, w.HANDLE], w.HANDLE
    gdi.GetTextExtentPoint32W.argtypes = [w.HDC, w.LPCWSTR, c.c_int, c.POINTER(w.SIZE)]
    option = control(hwnd, 300)
    dc = user.GetDC(option)
    previous = gdi.SelectObject(dc, send(option, 0x31, 0, 0))
    option_text = read(hwnd, 300)
    size = w.SIZE()
    try:
        assert gdi.GetTextExtentPoint32W(dc, option_text, len(option_text), c.byref(size))
    finally:
        gdi.SelectObject(dc, previous)
        user.ReleaseDC(option, dc)
    try:
        for width, height, wide in ((700, 490, False), (1100, 575, True)):
            assert user.SetWindowPos(hwnd, None, 0, 0, round(width*dpi/96), round(height*dpi/96), 0x16)
            frame, caption = rect(hwnd), rect(control(hwnd, 0xf060))
            boxes = {i: rect(control(hwnd, i)) for i in (300, 303, 304, 305, 306, 307, 308, 309, 310, 313, 404, 406)}
            for bounds in boxes.values():
                assert frame.left < bounds.left < bounds.right < frame.right
                assert caption.bottom + round(16*dpi/96) <= bounds.top < bounds.bottom < frame.bottom
            assert boxes[303].right < boxes[304].left and boxes[305].right < boxes[308].left
            # 端口标签与输入外框同宽。「浏览」和端口共用右列，目录与监听地址共用左列。
            addr, port, folder = (rect(control(hwnd, i)) for i in (330, 331, 332))
            assert (port.left, port.right) == (boxes[308].left, boxes[308].right)
            assert (addr.left, addr.right) == (folder.left, folder.right)
            assert boxes[313].right < boxes[406].left and not control(hwnd, 402) and not control(hwnd, 403)
            assert not control(hwnd, 311) and not control(hwnd, 405)
            assert boxes[310].right < boxes[404].left and boxes[404].top <= boxes[310].top < boxes[404].bottom
            assert boxes[309].bottom < boxes[300].top and boxes[309].left > frame.left + (frame.right-frame.left)//2
            assert boxes[306].top == boxes[307].top and boxes[306].right < boxes[307].left
            # 复选框自绘为滑块，确认完整协议名称与滑轨在最窄布局中也能并列。
            assert boxes[300].right-boxes[300].left >= size.cx + round(55*dpi/96)
            if wide:
                assert boxes[406].right < boxes[310].left and boxes[310].top < boxes[313].top
            else:
                assert boxes[310].top > boxes[313].bottom
    finally:
        user.SetWindowPos(hwnd, None, original.left, original.top, original.right-original.left,
                          original.bottom-original.top, 0x14)


def check_field_focus(hwnd):
    """普通输入框可切换焦点；停服时的相对路径输出禁用，鼠标和 Tab 均会跳过。"""
    output = control(hwnd, 310)
    kind = c.create_unicode_buffer(24)
    user.GetClassNameW(output, kind, len(kind))
    assert kind.value.casefold() == 'edit' and user.GetWindowLongW(output, -16) & 0x800
    assert not user.IsWindowEnabled(output)

    dpi = user.GetDpiForWindow(hwnd)
    def click_padding(field):
        bounds = w.RECT()
        user.GetWindowRect(control(hwnd, field), c.byref(bounds))
        point = w.POINT(bounds.left-round(4*dpi/96), (bounds.top+bounds.bottom)//2)
        user.ScreenToClient(hwnd, c.byref(point))
        send(hwnd, 0x0201, 1, (point.y << 16) | (point.x & 0xffff))
        send(hwnd, 0x0202, 0, (point.y << 16) | (point.x & 0xffff))

    for field in (306, 307, 304):
        user.RedrawWindow(hwnd, None, None, 0x0181)
        click_padding(field)
        assert focused_control(hwnd) == control(hwnd, field)
        dirty = w.RECT()
        # 有的桌面在查询前已完成绘制；仍在排队的焦点更新必须远小于整个窗体。
        if user.GetUpdateRect(hwnd, c.byref(dirty), False):
            frame = w.RECT()
            user.GetClientRect(hwnd, c.byref(frame))
            assert dirty.bottom-dirty.top < frame.bottom // 2
    click_padding(310)
    assert focused_control(hwnd) == control(hwnd, 304)


def check_form_feedback(hwnd, screenshot):
    """启动时只提示当前错误；错误和标签同排，按钮、地址行不跳动，改对内容才撤下提示。"""
    def bounds(field):
        r = w.RECT()
        assert user.GetWindowRect(control(hwnd, field), c.byref(r))
        return r.left, r.top, r.right, r.bottom

    def submit(field, message):
        positions = [bounds(i) for i in (313, 310, 404)]
        send(control(hwnd, 313), 0xf5, 0, 0)
        assert user.IsWindowVisible(control(hwnd, 312)) and read(hwnd, 312) == message
        assert focused_control(hwnd) == control(hwnd, field)
        label, hint, edit = bounds(330 + field - 303), bounds(312), bounds(field)
        assert label[2] < hint[0] < hint[2] and label[1] <= hint[1] < hint[3] <= edit[1]
        assert positions == [bounds(i) for i in (313, 310, 404)]

    submit(306, '请填写用户名')
    if screenshot:
        from PIL import ImageGrab
        user.UpdateWindow(hwnd)
        image = ImageGrab.grab(window=hwnd)
        image.save(screenshot.with_name(screenshot.stem + '-validation.png'))
    original = w.RECT()
    assert user.GetWindowRect(hwnd, c.byref(original))
    dpi = user.GetDpiForWindow(hwnd)
    try:
        for width, height in ((700, 490), (1100, 575)):
            assert user.SetWindowPos(hwnd, None, 0, 0, round(width*dpi/96), round(height*dpi/96), 0x16)
            write(hwnd, 306, 'valid')
            write(hwnd, 306, '')
            submit(306, '请填写用户名')
    finally:
        user.SetWindowPos(hwnd, None, original.left, original.top, original.right-original.left,
                          original.bottom-original.top, 0x14)
    write(hwnd, 307, 'local-check')
    assert read(hwnd, 312) == '请填写用户名'
    write(hwnd, 306, '   ')
    assert read(hwnd, 312) == '请填写用户名'
    write(hwnd, 306, 'user:name')
    assert read(hwnd, 312) == '不能包含冒号'
    submit(306, '不能包含冒号')
    write(hwnd, 306, 'username')
    assert not user.IsWindowVisible(control(hwnd, 312))
    write(hwnd, 307, '')
    submit(307, '请填写密码')
    write(hwnd, 307, 'local-check')
    assert not user.IsWindowVisible(control(hwnd, 312))
    directory = read(hwnd, 305)
    write(hwnd, 305, '')
    submit(305, '请选择数据目录')
    write(hwnd, 305, directory)
    assert not user.IsWindowVisible(control(hwnd, 312))
    write(hwnd, 306, '')
    write(hwnd, 307, '')


def check_cold_start(exe):
    """同时启动只允许一个所有者；强制结束本测试的空闲进程后，下次启动应能重新取得锁。"""
    if user.FindWindowExW(None, None, 'PBsyncWebDavWindow', None):
        raise RuntimeError('当前桌面已有 WebDAV 窗口，避免操作已有实例')
    processes = []
    try:
        for _ in range(5):
            processes.append(subprocess.Popen([exe]))
        def elected():
            living = [p for p in processes if p.poll() is None]
            return len(living) == 1 and window(living[0].pid, 'PBsyncWebDavWindow')
        wait('并发启动选出唯一实例', elected)
        assert all(p.poll() in (0, None) for p in processes)
    finally:
        for proc in processes:
            if proc.poll() is None:
                proc.terminate()
            proc.wait(5)


def check_field_styles(hwnd, *, running=False, focused=False):
    """抽查绘制结果，输入区、只读地址和锁定参数须可分辨，聚焦后保持原有中性外缘。"""
    from PIL import ImageGrab
    user.UpdateWindow(hwnd)
    picture = ImageGrab.grab(window=hwnd).convert('RGB')
    dpi = user.GetDpiForWindow(hwnd)
    def pixel(field, offset):
        r = w.RECT()
        assert user.GetWindowRect(control(hwnd, field), c.byref(r))
        point = w.POINT(r.left + round(offset*dpi/96), (r.top+r.bottom)//2)
        user.ScreenToClient(hwnd, c.byref(point))
        return picture.getpixel((point.x, point.y))
    assert pixel(306, -4) == ((237,240,239) if running else (255,255,255))
    assert pixel(310, -4) == (243,247,245)
    # 数据目录和连接路径在可编辑、只读及停服状态都应有清晰的深色字芯。
    # 只取原生文字控件的客户区，避开外框，并兼容系统选择的灰阶或子像素平滑。
    for field in (305, 310):
        r = w.RECT()
        assert user.GetWindowRect(control(hwnd, field), c.byref(r))
        origin = w.POINT(r.left, r.top)
        user.ScreenToClient(hwnd, c.byref(origin))
        area = picture.crop((origin.x, origin.y, origin.x+r.right-r.left, origin.y+r.bottom-r.top))
        colors = area.getcolors(area.width * area.height)
        assert sum(count for count, rgb in colors if max(rgb) < 90) >= 4, f'路径文字过浅: {field}'
    if focused:
        assert pixel(306, -10) != (0,110,92)


def check_status_pulse(hwnd, running):
    """采样实际显示的状态点，启用系统动画时外圈应变化；停止或减少动画时应保持静止。"""
    from PIL import ImageGrab
    badge = control(hwnd, 309)
    motion = w.BOOL()
    assert user.SystemParametersInfoW(0x1042, 0, c.byref(motion), 0)  # SPI_GETCLIENTAREAANIMATION
    dpi = user.GetDpiForWindow(badge)
    tone = (0, 110, 92) if running else (232, 238, 235)
    def sample():
        # ImageGrab 抓取整窗。托盘恢复时按当前窗口和子控件的实际位置换算像素坐标。
        bounds, frame = w.RECT(), w.RECT()
        assert user.GetWindowRect(badge, c.byref(bounds)) and user.GetWindowRect(hwnd, c.byref(frame))
        x, y = bounds.left-frame.left, (bounds.top+bounds.bottom)//2-frame.top
        picture = ImageGrab.grab(window=hwnd).convert('RGB')
        return tuple(picture.getpixel((x+round(offset*dpi/96), y)) for offset in range(10,31))
    # 窗口先可见，托盘恢复后的首帧稍后送达。从正确的首帧开始，连续检查整段状态动画。
    def painted():
        row = sample()
        return row if tone in row else None
    samples = {wait('状态徽标完成首帧绘制', painted)}
    for _ in range(10):
        row = sample()
        assert tone in row
        samples.add(row)
        time.sleep(.1)
    assert (len(samples) > 1) == bool(running and motion.value), (len(samples), running, motion.value)


def check_lan_port(hwnd, address, root):
    """仅在显式验收局域网时，以随机临时凭据在选定网卡上检查实际端口与两个客户端地址。"""
    with socket.socket() as available:
        available.bind((address, 0))
        port = available.getsockname()[1]
    password = secrets.token_urlsafe(24)
    auth = 'Basic ' + base64.b64encode(('qa:' + password).encode()).decode()
    write(hwnd, 304, str(port))
    write(hwnd, 305, str(root / 'lan'))
    write(hwnd, 306, 'qa')
    write(hwnd, 307, password)
    click(hwnd, 313)
    base = f'http://{address}:{port}/dav/'
    wait('绑定局域网自定义端口', lambda: read(hwnd, 310) == base)
    assert request(port, 'PROPFIND', '/dav/', auth=auth, host=address, Depth='1')[0] == 207
    click(hwnd, 313)
    wait('停止后可编辑同一端口', lambda: user.IsWindowEnabled(control(hwnd, 304)) and read(hwnd, 304) == str(port))
    write(hwnd, 306, '')
    write(hwnd, 307, '')


def check(exe, root, screenshot=None, lan=False):
    app = subprocess.Popen([exe])
    try:
        hwnd = wait('显示 WebDAV 窗体', lambda: window(app.pid, 'PBsyncWebDavWindow'))
        assert user.FindWindowExW(None, None, 'PBsyncWebDavWindow', 'PB Sync WebDAV 服务') == hwnd
        wait('创建编辑控件', lambda: control(hwnd, 303))
        wait('显示无边框窗体', lambda: user.IsWindowVisible(hwnd) and not user.GetWindowLongW(hwnd, -16) & 0x00c00000)
        idle_icon = wait('初始停止图标', lambda: send(hwnd, 0x7f, 0, 0))
        verify_icon(idle_icon, False)
        assert read(hwnd, 309) == '已停止' and not user.IsWindowVisible(control(hwnd, 312))
        assert read(hwnd, 313) == '启动服务' and not user.IsWindowEnabled(control(hwnd, 404))
        assert not control(hwnd,335) and read(hwnd,310) == '/dav/', '停服时显示默认相对路径'
        check_window_corners(hwnd, resize=True)
        check_layout(hwnd)
        check_address_dropdown(hwnd)
        check_field_focus(hwnd)
        check_directory_picker(app.pid, hwnd)
        if screenshot:
            from PIL import ImageGrab
            user.UpdateWindow(hwnd)
            ImageGrab.grab(window=hwnd).save(screenshot)
            check_field_styles(hwnd)
        check_form_feedback(hwnd, screenshot)
        # 尚未启动服务时关闭窗口同样驻留，托盘键盘激活可以重新打开配置。
        assert user.PostMessageW(hwnd, 0x0010, 0, 0)
        wait('停止时关闭到托盘', lambda: not user.IsWindowVisible(hwnd))
        assert user.PostMessageW(hwnd, TRAY, 0, (1 << 16) | 0x0401)
        wait('托盘恢复停止窗口', lambda: user.IsWindowVisible(hwnd))
        # 所有配置都在当前页面。协议只看原生复选框，切换不得丢失网卡、凭据或各自的端口。
        https = control(hwnd, 300)
        assert read(hwnd, 300) == '启用 HTTPS' and (user.GetWindowLongW(https, -16) & 0xf) == 3
        assert not control(hwnd, 301) and not control(hwnd, 302) and not send(https, 0xf0, 0, 0)
        combo = control(hwnd, 303)
        # 有网卡时首选第一张网卡，回环始终在列表末尾。
        options = []
        for i in range(send(combo, 0x146, 0, 0)):
            value = c.create_unicode_buffer(64)
            assert send(combo, 0x148, i, c.addressof(value)) > 0
            options.append(value.value)
        assert options[-1] == '127.0.0.1' and options[0] == read(hwnd, 303) and len(set(options)) == len(options)
        print('监听地址顺序:', ', '.join(options), flush=True)
        if len(options) > 1:
            assert read(hwnd, 304) == '49178' and user.IsWindowEnabled(control(hwnd, 304))
            write(hwnd, 304, '8081')
            click(hwnd, 300)
            wait('HTTPS 保留网卡', lambda: read(hwnd, 304) == '49177' and read(hwnd, 303) == options[0])
            click(hwnd, 300)
            wait('HTTP 保留网卡与自定义端口', lambda: read(hwnd, 304) == '8081' and read(hwnd, 303) == options[0])
            for invalid in ('0', '65536'):
                write(hwnd, 304, invalid)
                send(control(hwnd, 313), 0xf5, 0, 0)
                assert '65535' in read(hwnd, 312) and user.IsWindowEnabled(control(hwnd, 304)) and read(hwnd, 310) == '/dav/'
            if lan:
                check_lan_port(hwnd, options[0], root)
            send(combo, 0x14e, len(options)-1, 0)
            send(hwnd, 0x111, (1 << 16) | 303, combo)
        assert read(hwnd, 303) == '127.0.0.1' and read(hwnd, 304) == '49176' and user.IsWindowEnabled(control(hwnd, 304))
        send(combo, 0x14f, 1, 0)
        assert send(combo, 0x157, 0, 0), '自绘地址控件仍能打开原生列表'
        send(combo, 0x14f, 0, 0)
        write(hwnd, 304, '51001')
        click(hwnd, 300)
        wait('启用 HTTPS', lambda: send(https, 0xf0, 0, 0) == 1 and read(hwnd, 304) == '49177')
        assert read(hwnd, 303) == '127.0.0.1'
        click(hwnd, 300)
        wait('恢复 HTTP 自定义端口', lambda: not send(https, 0xf0, 0, 0) and read(hwnd, 304) == '51001')
        assert send(control(hwnd, 307), 0xd2, 0, 0)  # EM_GETPASSWORDCHAR
        write(hwnd, 305, str(root))
        # 点击输入框外圈内侧也能获得焦点；通过键盘消息写入实际用户名。
        edit = control(hwnd, 306)
        r = w.RECT()
        assert user.GetWindowRect(edit, c.byref(r))
        point = w.POINT(r.left - 2, (r.top+r.bottom)//2)
        user.ScreenToClient(hwnd, c.byref(point))
        send(hwnd, 0x0201, 1, (point.y << 16) | (point.x & 0xffff))
        assert focused_control(hwnd) == edit
        if screenshot:
            check_field_styles(hwnd, focused=True)
        # 模拟用户给出的四次按键，随后验证 Unicode 和旧式 IME 提交均不能覆盖选区。
        for _ in range(4):
            assert user.PostMessageW(edit, 0x0100, 0x41, 0x001e0001)
            assert user.PostMessageW(edit, 0x0101, 0x41, 0xc01e0001)
        wait('连续四个字母直接上屏', lambda: read(hwnd, 306) == 'aaaa')
        # 预编辑也可能显示 aaaa；数字 1 须作为用户名追加，不能被候选菜单截获。
        assert user.PostMessageW(edit, 0x0100, 0x31, 0x00020001)
        assert user.PostMessageW(edit, 0x0101, 0x31, 0xc0020001)
        wait('数字直接上屏', lambda: read(hwnd, 306) == 'aaaa1')
        send(edit, 0x0102, 8, 1)
        send(edit, 0x00b1, 1, 3)
        for char in '测试':
            send(edit, 0x0102, ord(char), 1)
            send(edit, 0x0286, ord(char), 1)  # WM_IME_CHAR
            send(edit, 0x0109, ord(char), 1)  # WM_UNICHAR
        mixed = c.create_unicode_buffer('a中b')
        send(edit, 0x00c2, 1, c.addressof(mixed))
        assert not send(edit, 0x000c, 0, c.addressof(mixed))
        assert read(hwnd, 306) == 'aaaa' and send(edit, 0x00b0, 0, 0) == (3 << 16) | 1
        click(hwnd, 313)
        wait('缺少密码不可启动', lambda: '密码' in read(hwnd, 312) and user.IsWindowVisible(control(hwnd, 312)))
        assert read(hwnd, 309) == '已停止'
        write(hwnd, 307, 'window-test-only')
        # 只在临时回环端口检查 HTTPS 前缀和明文隔离，不变更系统 TLS 证书绑定。
        click(hwnd, 300)
        wait('重新选择 HTTPS', lambda: send(https, 0xf0, 0, 0) == 1)
        with socket.socket() as available:
            available.bind(('127.0.0.1', 0))
            tls_port = available.getsockname()[1]
        write(hwnd, 304, str(tls_port))
        click(hwnd, 313)
        wait('注册 HTTPS 监听', lambda: read(hwnd, 310) == f'https://127.0.0.1:{tls_port}/dav/')
        assert not user.IsWindowEnabled(https)
        try:
            assert request(tls_port, 'PROPFIND', '/dav/', Depth='1')[0] != 207
        except (OSError, http.client.HTTPException):
            pass
        click(hwnd, 313)
        wait('停止后协议可编辑', lambda: user.IsWindowEnabled(https) and read(hwnd, 310) == '/dav/')
        click(hwnd, 300)
        wait('取消 HTTPS 转为 HTTP', lambda: not send(https, 0xf0, 0, 0) and read(hwnd, 304) == '51001')
        # 用普通 TCP 监听占住新端口，失败后应能原地重试。
        with socket.socket() as reserved:
            reserved.bind(('127.0.0.1', 0))
            reserved.listen()
            port = reserved.getsockname()[1]
            write(hwnd, 304, str(port))
            click(hwnd, 313)
            wait('监听冲突', lambda: bool(read(hwnd, 312)) and user.IsWindowVisible(control(hwnd, 312))
                 and user.IsWindowEnabled(control(hwnd, 313)))
            assert read(hwnd, 310) == '/dav/'
        click(hwnd, 313)
        url = f'http://127.0.0.1:{port}/dav/'
        wait('启动服务', lambda: read(hwnd, 310) == url)
        assert read(hwnd, 309) == '运行中' and not user.IsWindowVisible(control(hwnd, 312))
        assert read(hwnd, 313) == '停止服务' and user.IsWindowEnabled(control(hwnd, 404))
        if screenshot:
            check_field_styles(hwnd, running=True)
            check_status_pulse(hwnd, True)
        assert not user.IsWindowEnabled(control(hwnd, 304))
        assert read(hwnd, 404) == '复制连接地址'
        active_icon = send(hwnd, 0x7f, 0, 0)
        assert active_icon and active_icon != idle_icon
        verify_icon(active_icon, True)
        obj = '/dav/' + hashlib.sha256(b'first').hexdigest() + '.pbo'
        assert request(port, 'PUT', obj, b'first')[0] == 428
        assert request(port, 'PUT', obj, b'first', **{'If-None-Match': '*'})[0] == 201
        assert request(port, 'PUT', obj, b'other', **{'If-None-Match': '*'})[0] == 412
        check_browser_download(port, obj, b'first')
        status, listing = request(port, 'PROPFIND', '/dav/', b'<propfind/>', Depth='1')
        assert status == 207 and obj.encode() in listing
        assert request(port, 'GET', '/dav/vault/space.pbsync')[0] == 404
        assert request(port, 'PUT', '/dav/vault/' + 'a' * 36 + '.extra.pbop', b'x', **{'If-None-Match': '*'})[0] == 404
        # 两个窗口按钮均收起至托盘，服务和认证信息在隐藏与恢复之间继续有效。
        click(hwnd, 0xf020)
        wait('最小化到托盘', lambda: not user.IsWindowVisible(hwnd))
        # 重复双击只唤起原有窗口；不重建监听、不丢失参数。无窗口测试入口也不能抢占实例。
        assert subprocess.run([exe], timeout=8).returncode == 0
        wait('重启入口恢复已有窗口', lambda: user.IsWindowVisible(hwnd))
        assert window(app.pid, 'PBsyncWebDavWindow') == hwnd and read(hwnd, 306) == 'aaaa'
        assert subprocess.run([exe, '--fixture'], stdin=subprocess.DEVNULL, timeout=4).returncode == 183
        click(hwnd, 0xf020)
        wait('再次收起窗口', lambda: not user.IsWindowVisible(hwnd))
        assert request(port, 'GET', obj) == (200, b'first')
        tray_command(app.pid, hwnd, 401, True)
        wait('从托盘恢复', lambda: user.IsWindowVisible(hwnd))
        click(hwnd, 0xf060)
        wait('关闭到托盘', lambda: not user.IsWindowVisible(hwnd))
        assert request(port, 'GET', obj) == (200, b'first')
        # 在客户端暂停传输时从右键菜单停止；只在完整接收后才写入库。
        with socket.create_connection(('127.0.0.1', port), timeout=3) as upload:
            upload.sendall((f'PUT /dav/manifest.pbv HTTP/1.1\r\nHost: 127.0.0.1:{port}\r\n'
                            f'Authorization: {AUTH}\r\nIf-None-Match: *\r\nContent-Length: 80\r\n\r\npart').encode())
            tray_command(app.pid, hwnd, 403, True)
            wait('停止状态图标', lambda: send(hwnd, 0x7f, 0, 0) == idle_icon and read(hwnd, 309) == '已停止' and read(hwnd, 310) == '/dav/')
        assert read(hwnd, 313) == '启动服务' and not user.IsWindowEnabled(control(hwnd, 404))
        assert user.IsWindowEnabled(control(hwnd, 304))
        if screenshot:
            tray_command(app.pid, hwnd, 401, False)
            wait('显示已停止的状态点', lambda: user.IsWindowVisible(hwnd))
            check_status_pulse(hwnd, False)
            click(hwnd, 0xf020)
            wait('再次收起已停止的窗口', lambda: not user.IsWindowVisible(hwnd))
        assert not (root / 'manifest.pbv').exists() and not list(root.glob('.pending-*')) and not user.IsWindowVisible(hwnd)
        tray_command(app.pid, hwnd, 402, False)
        wait('托盘重启', lambda: read(hwnd, 310) == url)
        assert request(port, 'GET', obj) == (200, b'first')
        assert request(port, 'PUT', '/dav/manifest.pbv', b'complete', **{'If-None-Match': '*'})[0] == 201
        tray_command(app.pid, hwnd, 406, True)
        assert app.wait(5) == 0
        with socket.socket() as probe:
            assert probe.connect_ex(('127.0.0.1', port)) != 0
        print('Native WebDAV: configuration, HTTP read/write, tray icons, minimize/close, context-menu start/stop/restore/exit passed.')
    finally:
        if app.poll() is None:
            app.terminate()
            app.wait(5)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--exe', type=Path, default=ROOT / 'build/windows/PBsync-WebDAV.exe')
    parser.add_argument('--screenshot', type=Path, help='可选，保存尚未输入凭据的初始窗体')
    parser.add_argument('--legacy-fixture', action='store_true', help='额外验证已有脚本命令与原生 EXE 的兼容性')
    parser.add_argument('--lan', action='store_true', help='在本机私网网卡上短时验证自定义 HTTP 端口')
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as directory:
        check_cold_start(args.exe)
        check(args.exe, Path(directory) / '合成 数据', args.screenshot, args.lan)
        if args.legacy_fixture:
            check_fixture_wrapper(Path(directory) / '旧命令示例')
