"""在隔离桌面验证地址列表、逐行复制、持久化和运行中移除，只操作临时配置与回环服务。"""
import argparse
import ctypes as c
from ctypes import wintypes as w
import json
import os
from pathlib import Path
import socket
import tempfile
from urllib.parse import quote

from webdav_clipboard_check import clipboard_text, private_desktop
from webdav_vault_check import MANIFEST, request
from webdav_window_check import check_layout, click, control, read, send, user, wait, window, write
from webdav_window_check import focused_control


def select(hwnd, field, index):
    """从真实下拉框提交选择，使窗口按与鼠标选择相同的通知更新地址。"""
    combo = control(hwnd, field)
    assert send(combo, 0x14e, index, 0) == index
    send(hwnd, 0x111, (1 << 16) | field, combo)


def check(exe, root):
    os.environ["LOCALAPPDATA"] = str(root)
    named = root / "default" / "工作 资料"
    config = named.parent / "webdav-directories.json"
    # 同一数据目录内的清单只含名称，换到另一位置时不能自动发布该位置已有的文件夹。
    legacy = "legacy"
    old = named.parent / legacy
    old.mkdir(parents=True)
    (old / MANIFEST).write_bytes(b"previous vault")
    config.write_text(json.dumps([legacy]), encoding="utf-8")
    route = quote(named.name) + "/"
    with socket.socket() as sock:
        sock.bind(("127.0.0.1", 0))
        port = sock.getsockname()[1]
    with private_desktop(exe) as (launch, exited):
        def start():
            proc = launch()
            hwnd = wait("服务窗体", lambda: window(proc.pid, "GsyncWebDavWindow"))
            user.ShowWindow(hwnd, 5)
            wait("地址列表已就绪", lambda: read(hwnd, 1000) == "默认目录" and read(hwnd, 313) == "启动服务")
            # 首次打开和重启都先显示真实资源路径，启动后再带上本次监听的主机与端口。
            write(hwnd, 305, str(root / "empty"))
            assert read(hwnd, 310) == "/dav/" and not (root / "empty").exists()
            assert not user.IsWindowEnabled(control(hwnd, 404))
            select(hwnd, 303, send(control(hwnd, 303), 0x146, 0, 0) - 1)
            for field, value in ((304, str(port)), (305, str(root / "default")), (306, "fixture"), (307, "fixture-only")):
                write(hwnd, field, value)
            assert read(hwnd, 1005) == "/dav/legacy/"
            click(hwnd, 313)
            wait("回环服务已启动", lambda: read(hwnd, 313) == "停止服务")
            return proc, hwnd

        proc, hwnd = start()
        check_layout(hwnd)
        # 服务自身的目录清单和写锁不能以 WebDAV 文件或子目录的形式对外可见。
        listing = request(port, "PROPFIND", "", Depth="1")[2]
        for metadata in (config.name, config.name + ".lock", ".gsync-writer.lock"):
            assert metadata.encode() not in listing and request(port, "GET", metadata)[0] == 404
        assert request(port, "GET", "legacy/" + MANIFEST)[2] == b"previous vault"

        base = f"http://127.0.0.1:{port}/dav/"

        def visible(field):
            child = control(hwnd, field)
            return child and bool(user.GetWindowLongW(child, -16) & 0x10000000)

        def bounds(field):
            box = w.RECT()
            assert user.GetWindowRect(control(hwnd, field), c.byref(box))
            return box.left, box.top, box.right, box.bottom

        def press(key):
            # 按键经过窗体的实际消息循环，覆盖原生对话框导航及 Enter/Esc 路径。
            source = control(hwnd, 317)
            assert user.PostMessageW(source, 0x0100, key, 1)
            assert user.PostMessageW(source, 0x0101, key, 0xc0000001)

        def rows():
            # 读取真实可见的行控件，而不是检查配置来推断界面显示结果。
            result = {}
            slot = 0
            while visible(1000 + slot * 4):
                label = 1000 + slot * 4
                output, copy = (label + 1, label + 2) if slot else (310, 404)
                result[read(hwnd, label)] = (read(hwnd, output), copy, label + 3)
                slot += 1
            return result

        def edit_name():
            if not visible(315):
                send(hwnd, 0x115, 6, control(hwnd, 319))  # 添加入口随默认目录回到视口。
            assert visible(315) and read(hwnd, 315) == "添加目录"
            click(hwnd, 315)
            wait("页内目录名输入框", lambda: visible(317))
            assert user.IsWindowEnabled(hwnd) and not window(proc.pid, "#32770")
            wait("名称输入框已就绪", lambda: focused_control(hwnd) == control(hwnd, 317))
            assert visible(320) and visible(316) and not user.IsWindowEnabled(control(hwnd, 320))
            # 打开即滚到末尾，草稿跟在配置中的最后一个目录之后，操作按钮与上一行对齐。
            last_name = json.loads(config.read_text(encoding="utf-8"))[-1]
            shown = rows()
            assert next(reversed(shown)) == last_name
            _, copy, remove = shown[last_name]
            confirm, cancel = bounds(320), bounds(316)
            assert bounds(copy)[3] < bounds(317)[1] and confirm[1] == cancel[1]
            assert bounds(copy)[0::2] == confirm[0::2] and bounds(remove)[0::2] == cancel[0::2]
            assert bounds(317)[2] < confirm[0] or bounds(317)[3] <= confirm[1]

        def add(name):
            edit_name()
            write(hwnd, 317, name)
            click(hwnd, 320)
            wait("新地址已列出", lambda: not visible(317) and name in rows())
            assert next(reversed(rows())) == name

        def assert_copy(name, url):
            value, button, _ = rows()[name]
            assert value == url
            click(hwnd, button)
            wait("复制本行地址", lambda: clipboard_text() == url)

        def check_action(name, button, title):
            # 行末图标与同一行的复制按钮等宽对齐，原生名称用于读屏和悬停提示。
            assert visible(button) and read(hwnd, button) == title
            copy, action = w.RECT(), w.RECT()
            assert user.GetWindowRect(control(hwnd, rows()[name][1]), c.byref(copy))
            assert user.GetWindowRect(control(hwnd, button), c.byref(action))
            assert copy.top == action.top and copy.bottom == action.bottom and copy.right < action.left
            assert copy.right - copy.left == action.right - action.left
            return action.right

        assert not control(hwnd, 314) and not visible(rows()["默认目录"][2])
        assert check_action("默认目录", 315, "添加目录") == check_action("legacy", rows()["legacy"][2], "移除目录")
        tips = window(proc.pid, "tooltips_class32")
        assert tips and send(tips, 0x040d, 0, 0) >= 1 + 2 * len(rows())  # TTM_GETTOOLCOUNT
        assert_copy("默认目录", base)
        assert_copy("legacy", base + "legacy/")
        edit_name()
        write(hwnd, 317, "discard")
        press(27)
        wait("取消添加", lambda: not visible(317))
        assert not (named.parent / "discard").exists()
        edit_name()
        original = [bounds(i) for i in (317, 318, 320, 316)]
        # 名称错误留在添加表单，现有目录仍可复制和访问。
        for invalid in ("../other", str(old), "NUL.txt", "name.", "LEGACY"):
            write(hwnd, 317, invalid)
            click(hwnd, 320)
            wait("名称校验", lambda: "目录名" in read(hwnd, 318))
            assert json.loads(config.read_text(encoding="utf-8")) == [legacy]
            assert user.IsWindowEnabled(control(hwnd, rows()["默认目录"][1]))
            assert [bounds(i) for i in (317, 318, 320, 316)] == original
        write(hwnd, 317, named.name)
        assert read(hwnd, 318) == "/dav/" + route
        press(13)
        wait("三个地址同时可见", lambda: not visible(317) and len(rows()) == 3)
        assert_copy(named.name, base + route)
        assert json.loads(config.read_text(encoding="utf-8")) == [legacy, named.name]
        assert request(port, "PUT", route + MANIFEST, b"fixture", **{"If-None-Match": "*"})[0] == 201
        assert request(port, "GET", MANIFEST)[0] == 404
        assert request(port, "GET", "legacy/" + MANIFEST)[2] == b"previous vault"
        click(hwnd, 406)
        exited(proc, 0)

        proc, hwnd = start()
        assert_copy(named.name, base + route)
        assert request(port, "GET", route + MANIFEST)[2] == b"fixture"
        click(hwnd, rows()[named.name][2])
        wait("仅移除指定行", lambda: set(rows()) == {"默认目录", "legacy"})
        assert request(port, "GET", route + MANIFEST)[0] == 404
        assert (named / MANIFEST).read_bytes() == b"fixture" and json.loads(config.read_text(encoding="utf-8")) == [legacy]
        add(named.name)
        assert request(port, "GET", route + MANIFEST)[2] == b"fixture"

        # 最小窗口有溢出时，滚动只改变展示范围。滚走的默认地址与其他地址仍同时在线。
        dpi = user.GetDpiForWindow(hwnd)
        assert user.SetWindowPos(hwnd, None, 0, 0, round(700*dpi/96), round(490*dpi/96), 0x16)
        for name in ("work", "home", "travel", "archive"):
            add(name)
        assert visible(319) and "默认目录" not in rows() and not visible(315)
        assert_copy("archive", base + "archive/")
        send(hwnd, 0x111, 407, 0)
        assert clipboard_text() == base
        assert request(port, "GET", "legacy/" + MANIFEST)[2] == b"previous vault"
        send(hwnd, 0x115, 6, control(hwnd, 319))  # SB_TOP
        check_action("默认目录", 315, "添加目录")
        assert_copy("默认目录", base)
        point = w.RECT()
        assert user.GetWindowRect(control(hwnd, 310), c.byref(point))
        coords = (point.left & 0xffff) | ((point.top & 0xffff) << 16)
        send(hwnd, 0x020a, (-120 & 0xffff) << 16, coords)
        assert next(iter(rows())) == "legacy"
        assert not visible(315)
        check_action("legacy", rows()["legacy"][2], "移除目录")
        send(hwnd, 0x115, 7, control(hwnd, 319))  # SB_BOTTOM
        click(hwnd, rows()["archive"][2])
        wait("滚动后移除正确地址", lambda: "archive" not in rows() and "travel" in rows())
        assert request(port, "PROPFIND", "archive/", Depth="0")[0] == 404
        assert request(port, "PROPFIND", "travel/", Depth="0")[0] == 207
        # 窄列布局分两层显示，草稿在滚动时可继续编辑；取消不能发布路径。
        assert user.SetWindowPos(hwnd, None, 0, 0, round(1100*dpi/96), round(600*dpi/96), 0x16)
        edit_name()
        write(hwnd, 317, "unfinished")
        before = [bounds(i) for i in (317, 318, 320, 316)]
        assert visible(319)
        send(hwnd, 0x115, 6, control(hwnd, 319))
        assert next(iter(rows())) == "默认目录"
        send(hwnd, 0x115, 7, control(hwnd, 319))
        assert next(reversed(rows())) == "travel"
        assert read(hwnd, 317) == "unfinished" and before == [bounds(i) for i in (317, 318, 320, 316)]
        click(hwnd, 316)
        wait("叉号取消并回到添加入口", lambda: not visible(317) and visible(315))
        assert not (named.parent / "unfinished").exists()
        click(hwnd, 313)
        wait("停服后各行禁止复制", lambda: read(hwnd, 309) == "已停止")
        for name, (url, button, _) in rows().items():
            expected = "/dav/" if name == "默认目录" else "/dav/" + quote(name) + "/"
            assert url == expected and not user.IsWindowEnabled(control(hwnd, button))
        add("reports")
        assert rows()["reports"][0] == "/dav/reports/"
        click(hwnd, 406)
        exited(proc, 0)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("exe", type=Path)
    with tempfile.TemporaryDirectory() as tmp:
        check(parser.parse_args().exe.resolve(), Path(tmp))
    print("Concurrent connection URLs, per-row copy, scrolling, persistence and live removal passed")
