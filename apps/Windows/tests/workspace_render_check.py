"""在真实 Windows 桌面采样已解锁工作区，只打开临时生成的测试保险库。"""
import argparse
from contextlib import contextmanager, nullcontext
import ctypes as c
from ctypes import wintypes as w
from itertools import combinations
from pathlib import Path
import subprocess
import tempfile
import time

from PIL import Image, ImageChops, ImageDraw, ImageStat
from page_transition_check import configure_capture, pump_test_window, read_frame, visible_test_window
from silent_sync_check import ROOT, command, control, rect, send, set_text, user, wait
from vault_home_check import capture_affinity, client


PAGES = {100: ("收藏夹", 104), 101: ("密码库", 115), 102: ("连接与备份", 132)}
SYNC_ACTIONS = {117, 124, 128, 129, 132, 136}
flush = c.windll.dwmapi.DwmFlush


def wait_page(window, page):
    """确认页面专属控件已显示，同时响应底板窗口收到的所有者消息。"""
    def ready():
        pump_test_window()
        return user.IsWindowVisible(control(window, PAGES[page][1]))
    wait(PAGES[page][0], ready)


def go(window, page, move=None):
    """通过实际侧栏按钮切页，等到对应页面的专属控件完成布局。"""
    if move:
        click_control(control(window, page), move)
    else:
        send(control(window, page), 0x00F5, 0, 0)  # BM_CLICK
    wait_page(window, page)
    send(window, 0, 0, 0)
    # 离场后，隐藏的原生列表也应丢弃上一页的摘要。
    if page != 100:
        assert send(control(window, 104), 0x018B, 0, 0) == 0
    if page == 102:
        assert send(control(window, 105), 0x018B, 0, 0) == 0
    # 端点参考图应当取自在侧栏选中动画完成之后呈现的桌面。
    time.sleep(.22)
    flush()


def difference(first, second):
    return sum(ImageStat.Stat(ImageChops.difference(first, second)).mean) / 3


def relative(bounds, area):
    x, y, right, bottom = bounds
    return x-area[0], y-area[1], right-area[0], bottom-area[1]


def save_comparison(path, baseline, target, sample, delta):
    """按原状、目标、实测和差异排布，仅在显式诊断合成库时写入文件。"""
    size = (360, 220)
    sheet = Image.new("RGB", (size[0]*2, size[1]*2))
    for index, part in enumerate((baseline, target, sample, delta)):
        sheet.paste(part.resize(size, Image.Resampling.BOX), ((index % 2)*size[0], (index // 2)*size[1]))
    sheet.save(path)


def check_switches(window, area, first, second, round_trips, diagnostics, move=None):
    """监测所有有向切换；侧栏色块滑动是预期动画，其余区域必须属于同一完整页面。"""
    x, y, _, _ = rect(control(window, 100))
    _, _, right, bottom = rect(control(window, 102))
    rail = relative((x, y, right, bottom), area)

    def frame():
        image = read_frame(window, area, size=None)
        # 去除移动的浅色背景，但保留深色文字、图标，侧栏内容闪失仍应报错。
        ink = image.crop(rail).convert("L").point([0 if value < 145 else 255 for value in range(256)])
        image.paste(ink, rail)
        return image.resize((360, 220), Image.Resampling.BOX)

    go(window, first, move)
    before = frame()
    go(window, second, move)
    after = frame()
    gap = difference(before, after)
    assert gap > 2, (first, second, "切页后未显示不同内容", gap)
    worst = 0
    worst_tile = 0
    for target in (first, second) * round_trips:
        if move:
            click_control(control(window, target), move)
        else:
            command(window, target)
        frames = []
        for _ in range(5):
            flush()
            frames.append(frame())
        for index_in_switch, current in enumerate(frames):
            nearest = min((before, after), key=lambda ref: difference(current, ref))
            delta = ImageChops.difference(current, nearest)
            worst = max(worst, sum(ImageStat.Stat(delta).mean) / 3)
            # 分块检查可发现页面均值会掩盖的局部控件消失或残留。
            tiles = delta.convert("L").resize((15, 11), Image.Resampling.BOX)
            peak = tiles.getextrema()[1]
            if diagnostics and peak > max(12, worst_tile):
                save_comparison(diagnostics / f"switch-{first}-{second}-to-{target}-frame-{index_in_switch}.png",
                                before, after, current, delta)
            worst_tile = max(worst_tile, peak)
        try:
            wait_page(window, target)
        except AssertionError as error:
            visible = [n for n in range(100, 139) if user.IsWindowVisible(control(window, n))]
            state = (user.IsWindowEnabled(window), user.IsHungAppWindow(window), user.GetLastActivePopup(window) == window)
            raise AssertionError(f"目标 {target}，窗口状态（启用、无响应、无弹窗）{state}，可见控件 {visible}") from error
        send(window, 0, 0, 0)
    print(f"{PAGES[first][0]} ↔ {PAGES[second][0]}: {10*round_trips} 帧，整页最大均差 {worst:.3f}，局部最大均差 {worst_tile}", flush=True)
    assert worst < gap * .2 and worst_tile <= 12, (first, second, worst, gap, worst_tile)


@contextmanager
def test_pointer():
    """临时移动真实指针，检测人工接管，避免退出时覆盖用户的新位置。"""
    def position():
        point = w.POINT()
        assert user.GetCursorPos(c.byref(point))
        return point.x, point.y

    initial = last = position()

    def move(x, y):
        nonlocal last
        assert position() == last, "鼠标已由用户接管"
        assert user.SetCursorPos(x, y)
        last = (x, y)

    try:
        yield move
    finally:
        if position() == last:
            user.SetCursorPos(*initial)


def click_control(child, move, *, right_inset=None):
    """真实命中本次测试的控件才点击；下拉箭头可指定距右边缘的距离。"""
    left, top, right, bottom = rect(child)
    x = (left+right)//2 if right_inset is None else right-right_inset
    point = w.POINT(x, (top+bottom)//2)
    move(point.x, point.y)
    actual = w.POINT()
    assert user.GetCursorPos(c.byref(actual)) and (actual.x, actual.y) == (point.x, point.y)
    assert user.WindowFromPoint(actual) == child and user.IsWindowEnabled(child), "系统鼠标未命中测试控件"
    user.mouse_event(0x0002, 0, 0, 0, 0)  # MOUSEEVENTF_LEFTDOWN
    user.mouse_event(0x0004, 0, 0, 0, 0)  # MOUSEEVENTF_LEFTUP


def interactive_controls(window):
    """枚举当前页面所有可见输入框和可点击按钮，包含侧栏及随选中项出现的操作。"""
    results = {}
    for number in range(100, 139):
        child = control(window, number)
        if child and user.IsWindowVisible(child) and user.IsWindowEnabled(child):
            kind = c.create_unicode_buffer(64)
            user.GetClassNameW(child, kind, len(kind))
            if kind.value in ("Edit", "Button"):
                results[number] = rect(child)
    return results


def check_hover(window, area, page, move, diagnostics):
    """指针进入、横移、离开均取帧，分别比较被指向的控件和其余工作区。"""
    go(window, page, move)
    if page == 100:
        # 选中测试条目后，编辑、附件、排序、删除等操作才出现在收藏夹底部。
        items = control(window, 105)
        assert send(items, 0x0186, 0, 0) == 0
        send(window, 0x0111, 105 | (1 << 16), items)
        wait("收藏条目操作可见", lambda: user.IsWindowVisible(control(window, 110)))
        flush()
    controls = interactive_controls(window)
    expected = {100, 101, 102} | (SYNC_ACTIONS if page == 102 else {103, 106, 107})
    if page == 100:
        expected.update((110, 111, 112, 113, 133))
    elif page == 101:
        expected.update((110, 115, 137))
    assert expected <= controls.keys(), (page, expected - controls.keys())
    neutral = (area[0]+4, area[3]-4)
    if move:
        move(*neutral)
    flush()
    for number, bounds in controls.items():
        left, top, right, bottom = bounds
        box = relative((left-3, top-3, right+3, bottom+3), area)
        y = (top+bottom)//2
        baseline = read_frame(window, area, size=None)

        def samples(point, *, on_control):
            if move:
                move(*point)
            if on_control:
                assert user.WindowFromPoint(w.POINT(*point)) == control(window, number), (page, number, "鼠标未命中控件", point)
            if not move:
                # 共享桌面时将相同的进入、横移与离开消息只送给本次控件，保留用户的系统指针。
                if on_control:
                    client_point = w.POINT(*point)
                    assert user.ScreenToClient(control(window, number), c.byref(client_point))
                    send(control(window, number), 0x0200, 0, (client_point.y << 16) | (client_point.x & 0xffff))
                else:
                    send(control(window, number), 0x02A3, 0, 0)
            frames = []
            for _ in range(3):
                flush()
                frames.append(read_frame(window, area, size=None))
            return frames

        entered = samples((left+3, y), on_control=True)
        inside = samples(((left+right)//2, y), on_control=True)
        exited = samples(neutral, on_control=False)
        hover = inside[-1].crop(box)
        idle = baseline.crop(box)
        for sample in (*entered, *inside, *exited):
            field = sample.crop(box)
            field_delta = min(difference(field, idle), difference(field, hover))
            delta = ImageChops.difference(sample, baseline).convert("L")
            ImageDraw.Draw(delta).rectangle(box, fill=0)
            outside = delta.resize((40, 24), Image.Resampling.BOX).getextrema()[1]
            if diagnostics and (field_delta >= 1.5 or outside > 8):
                save_comparison(diagnostics / f"hover-{page}-{number}.png", baseline, inside[-1], sample,
                                ImageChops.difference(sample, baseline))
            assert field_delta < 1.5, (page, number, "控件内容闪变", field_delta)
            assert outside <= 8, (page, number, "控件外闪变", outside)
        assert difference(exited[-1].crop(box), idle) < 1.5, (page, number, "移出后未恢复")
    print(f"{PAGES[page][0]}：{len(controls)} 个输入框和按钮，{9*len(controls)} 帧，控件 ID {sorted(controls)}", flush=True)


def check(exe, seed, round_trips, diagnostics, checks, pointer="system"):
    """生成含收藏和登录记录的测试库，隔离最近位置；仅在密码处于遮罩状态时采样。"""
    configure_capture()
    user.WindowFromPoint.argtypes, user.WindowFromPoint.restype = [w.POINT], w.HWND
    with tempfile.TemporaryDirectory(prefix="pbsync-workspace-render-") as tmp:
        root = Path(tmp)
        subprocess.run([seed, root], capture_output=True, check=True)
        vault = root / "中文保险库.pbsync"
        assert vault.is_file()
        profile = root / "PBsync"
        profile.mkdir(exist_ok=True)
        (profile / "last-location").write_text(str(vault), encoding="utf-8")
        with client(exe, root) as window:
            set_text(control(window, 131), "测试口令")
            command(window, 106)
            wait("解锁后的收藏夹", lambda: user.IsWindowVisible(control(window, 104)))
            assert send(control(window, 105), 0x018B, 0, 0) > 0 and capture_affinity(window) == 0
            with visible_test_window(window):
                left, top, right, bottom = rect(window)
                area = (left+2, top+34, right-2, bottom-2)
                with (test_pointer() if pointer == "system" else nullcontext()) as move:
                    if checks in ("all", "switch"):
                        for first, second in combinations(PAGES, 2):
                            check_switches(window, area, first, second, round_trips, diagnostics, move)
                    if checks in ("all", "hover"):
                        for page in PAGES:
                            check_hover(window, area, page, move, diagnostics)
                go(window, 100)
                command(window, 107)
                wait("回到解锁页", lambda: user.IsWindowVisible(control(window, 131)))
                assert all(send(control(window, n), 0x018B, 0, 0) == 0 for n in (104, 105))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--exe", type=Path, default=ROOT/"build/windows/WindowCheck.exe")
    parser.add_argument("--round-trips", type=int, default=5, help="每对页面连续往返的次数")
    parser.add_argument("--check", choices=("all", "switch", "hover"), default="all", help="单独验收切页或悬停")
    parser.add_argument("--pointer", choices=("system", "messages"), default="system", help="移动系统指针，或只向测试控件发送鼠标消息")
    parser.add_argument("--diagnostics", type=Path, help="将合成测试库的异常帧和两个完整参照帧存到指定目录")
    args = parser.parse_args()
    if args.round_trips < 1:
        parser.error("往返次数须大于零")
    if args.diagnostics:
        args.diagnostics.mkdir(parents=True, exist_ok=True)
    check(args.exe.resolve(), ROOT/"build/windows/UnifiedVaultCheck.exe", args.round_trips, args.diagnostics, args.check, args.pointer)
