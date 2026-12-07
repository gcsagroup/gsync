"""驱动原生 WebDAV EXE 和真实弹出菜单。只操作本次进程及临时回环数据，不修改系统证书或防火墙。"""
import argparse
import base64
import ctypes as c
from ctypes import wintypes as w
import http.client
from pathlib import Path
import socket
import subprocess
import tempfile
import time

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
AUTH = 'Basic ' + base64.b64encode('测试:window-test-only'.encode()).decode()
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


def click(hwnd, field):
    assert user.PostMessageW(control(hwnd, field), 0xf5, 0, 0)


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


def request(port, method, path, body=None, auth=AUTH, **headers):
    with_connection = http.client.HTTPConnection('127.0.0.1', port, timeout=4)
    try:
        with_connection.request(method, path, body, {'Authorization': auth, **headers})
        response = with_connection.getresponse()
        return response.status, response.read()
    finally:
        with_connection.close()


def check_fixture_wrapper(root):
    """显式运行旧命令时仍能读取既有文件，启动脚本结束后原生服务应释放监听端口。"""
    script = ROOT / 'apps/Windows/tests/fixture-dav.ps1'
    folder = root / 'bookmarks'
    folder.mkdir(parents=True)
    (folder / 'space.pbsync').write_bytes(b'existing-fixture')
    with socket.socket() as reserved:
        reserved.bind(('127.0.0.1', 0))
        port = reserved.getsockname()[1]
    auth = 'Basic ' + base64.b64encode(b'qa:SYNTHETIC-webdav-secret').decode()
    proc = subprocess.Popen(['powershell.exe', '-NoProfile', '-File', str(script), '-Seed', str(root), '-Port', str(port)],
                            creationflags=subprocess.CREATE_NO_WINDOW)
    def ready():
        assert proc.poll() is None, '旧测试命令未能启动服务'
        try:
            return request(port, 'GET', '/dav/bookmarks/space.pbsync', auth=auth) == (200, b'existing-fixture')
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
    for cmd in (401, 402, 403, 404, 405, 406):
        assert cmd in ids
    assert bool(user.GetMenuState(menu, 402, 0) & 3) == running
    assert all(bool(user.GetMenuState(menu, cmd, 0) & 3) != running for cmd in (403, 404, 405))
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
            boxes = {i: rect(control(hwnd, i)) for i in (300, 303, 304, 305, 306, 307, 308, 309, 310, 311, 402, 403, 406)}
            for bounds in boxes.values():
                assert frame.left < bounds.left < bounds.right < frame.right
                assert caption.bottom + round(16*dpi/96) <= bounds.top < bounds.bottom < frame.bottom
            assert boxes[303].right < boxes[304].left and boxes[305].right < boxes[308].left
            assert boxes[402].right < boxes[403].left < boxes[406].left
            assert boxes[309].bottom < boxes[300].top and boxes[309].left > frame.left + (frame.right-frame.left)//2
            assert boxes[306].top == boxes[307].top and boxes[306].right < boxes[307].left
            # 复选框自绘为滑块，确认完整协议名称与滑轨在最窄布局中也能并列。
            assert boxes[300].right-boxes[300].left >= size.cx + round(55*dpi/96)
            if wide:
                assert boxes[406].right < boxes[310].left and boxes[310].top < boxes[402].top
            else:
                assert boxes[310].top > boxes[402].bottom
    finally:
        user.SetWindowPos(hwnd, None, original.left, original.top, original.right-original.left,
                          original.bottom-original.top, 0x14)


def check(exe, root, screenshot=None):
    app = subprocess.Popen([exe])
    try:
        hwnd = wait('显示 WebDAV 窗体', lambda: window(app.pid, 'PBsyncWebDavWindow'))
        wait('创建编辑控件', lambda: control(hwnd, 303))
        wait('显示无边框窗体', lambda: user.IsWindowVisible(hwnd) and not user.GetWindowLongW(hwnd, -16) & 0x00c00000)
        idle_icon = wait('初始停止图标', lambda: send(hwnd, 0x7f, 0, 0))
        verify_icon(idle_icon, False)
        assert read(hwnd, 309) == '已停止' and not user.IsWindowVisible(control(hwnd, 312))
        check_layout(hwnd)
        if screenshot:
            from PIL import ImageGrab
            user.UpdateWindow(hwnd)
            ImageGrab.grab(window=hwnd).save(screenshot)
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
        # 有网卡时首选第一张网卡；回环始终在列表末尾。所有实际服务读写先显式选择回环。
        options = []
        for i in range(send(combo, 0x146, 0, 0)):
            value = c.create_unicode_buffer(64)
            assert send(combo, 0x148, i, c.addressof(value)) > 0
            options.append(value.value)
        assert options[-1] == '127.0.0.1' and options[0] == read(hwnd, 303) and len(set(options)) == len(options)
        print('监听地址顺序:', ', '.join(options), flush=True)
        if len(options) > 1:
            assert read(hwnd, 304) == '49178' and not user.IsWindowEnabled(control(hwnd, 304))
            click(hwnd, 300)
            wait('HTTPS 保留网卡', lambda: read(hwnd, 304) == '49177' and read(hwnd, 303) == options[0])
            click(hwnd, 300)
            wait('HTTP 保留网卡', lambda: read(hwnd, 304) == '49178' and read(hwnd, 303) == options[0])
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
        write(hwnd, 306, '测试')
        click(hwnd, 402)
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
        click(hwnd, 402)
        wait('注册 HTTPS 监听', lambda: read(hwnd, 310) == f'https://127.0.0.1:{tls_port}/dav/bookmarks/')
        assert read(hwnd, 311) == f'https://127.0.0.1:{tls_port}/dav/vault/' and not user.IsWindowEnabled(https)
        try:
            assert request(tls_port, 'PROPFIND', '/dav/bookmarks/', Depth='1')[0] != 207
        except (OSError, http.client.HTTPException):
            pass
        click(hwnd, 403)
        wait('停止后协议可编辑', lambda: user.IsWindowEnabled(https) and not read(hwnd, 310))
        click(hwnd, 300)
        wait('取消 HTTPS 转为 HTTP', lambda: not send(https, 0xf0, 0, 0) and read(hwnd, 304) == '51001')
        # 用普通 TCP 监听占住新端口，失败后应能原地重试。
        with socket.socket() as reserved:
            reserved.bind(('127.0.0.1', 0))
            reserved.listen()
            port = reserved.getsockname()[1]
            write(hwnd, 304, str(port))
            click(hwnd, 402)
            wait('监听冲突', lambda: bool(read(hwnd, 312)) and user.IsWindowVisible(control(hwnd, 312))
                 and user.IsWindowEnabled(control(hwnd, 402)))
            assert not read(hwnd, 310)
        click(hwnd, 402)
        url = f'http://127.0.0.1:{port}/dav/'
        wait('启动服务', lambda: read(hwnd, 310) == url + 'bookmarks/')
        assert read(hwnd, 311) == url + 'vault/'
        assert read(hwnd, 309) == '运行中' and not user.IsWindowVisible(control(hwnd, 312))
        active_icon = send(hwnd, 0x7f, 0, 0)
        assert active_icon and active_icon != idle_icon
        verify_icon(active_icon, True)
        obj = '/dav/bookmarks/space.pbsync'
        assert request(port, 'GET', obj, auth='Basic wrong')[0] == 401
        assert request(port, 'PUT', obj, b'first')[0] == 428
        assert request(port, 'PUT', obj, b'first', **{'If-None-Match': '*'})[0] == 201
        assert request(port, 'PUT', obj, b'other', **{'If-None-Match': '*'})[0] == 412
        assert request(port, 'GET', obj) == (200, b'first')
        status, listing = request(port, 'PROPFIND', '/dav/bookmarks/', b'<propfind/>', Depth='1')
        assert status == 207 and obj.encode() in listing
        assert request(port, 'GET', '/dav/vault/space.pbsync')[0] == 404
        assert request(port, 'PUT', '/dav/vault/' + 'a' * 36 + '.extra.pbop', b'x', **{'If-None-Match': '*'})[0] == 404
        # 两个窗口按钮均收起至托盘，服务和认证信息在隐藏与恢复之间继续有效。
        click(hwnd, 0xf020)
        wait('最小化到托盘', lambda: not user.IsWindowVisible(hwnd))
        assert request(port, 'GET', obj) == (200, b'first')
        tray_command(app.pid, hwnd, 401, True)
        wait('从托盘恢复', lambda: user.IsWindowVisible(hwnd))
        click(hwnd, 0xf060)
        wait('关闭到托盘', lambda: not user.IsWindowVisible(hwnd))
        assert request(port, 'GET', obj) == (200, b'first')
        # 在客户端暂停传输时从右键菜单停止；只在完整接收后才写入库。
        with socket.create_connection(('127.0.0.1', port), timeout=3) as upload:
            upload.sendall((f'PUT /dav/vault/space.pbsync HTTP/1.1\r\nHost: 127.0.0.1:{port}\r\n'
                            f'Authorization: {AUTH}\r\nIf-None-Match: *\r\nContent-Length: 80\r\n\r\npart').encode())
            tray_command(app.pid, hwnd, 403, True)
            wait('停止状态图标', lambda: send(hwnd, 0x7f, 0, 0) == idle_icon and read(hwnd, 309) == '已停止' and not read(hwnd, 310))
        assert not list((root / 'vault').iterdir()) and not user.IsWindowVisible(hwnd)
        tray_command(app.pid, hwnd, 402, False)
        wait('托盘重启', lambda: read(hwnd, 310) == url + 'bookmarks/')
        assert request(port, 'GET', obj) == (200, b'first')
        assert request(port, 'PUT', '/dav/vault/space.pbsync', b'complete', **{'If-None-Match': '*'})[0] == 201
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
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as directory:
        check(args.exe, Path(directory) / '合成 数据', args.screenshot)
        if args.legacy_fixture:
            check_fixture_wrapper(Path(directory) / '旧命令示例')
