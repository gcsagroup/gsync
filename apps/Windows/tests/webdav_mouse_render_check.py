"""在交互桌面用系统鼠标验收 WebDAV 输入框与地址下拉框。临时窗体始终处于服务停止状态。"""
import argparse
import ctypes as c
from ctypes import wintypes as w
import os
from pathlib import Path
import subprocess
import tempfile
import time

from PIL import Image, ImageChops, ImageDraw, ImageStat
from page_transition_check import configure_capture, read_frame, visible_test_window
from silent_sync_check import ROOT, control, rect, send, user
from webdav_window_check import address_list_window, check_address_dropdown, focused_control, read, wait, window, write
from workspace_render_check import click_control, relative, test_pointer


def local_peak(delta):
    """按区域比较亮度差，避免小控件缺字被整窗平均值掩盖。"""
    return delta.convert('L').resize((42, 28), Image.Resampling.BOX).getextrema()[1]


def check_frames(before, after, frames, popup_region=None):
    """表单每个像素应接近切换前或后的状态；弹层动画另行检查。"""
    for frame in frames:
        delta = ImageChops.darker(ImageChops.difference(frame, before), ImageChops.difference(frame, after))
        if popup_region:
            ImageDraw.Draw(delta).rectangle(popup_region, fill=0)
        assert local_peak(delta) <= 8, '表单出现超出焦点或弹层变化的局部闪变'


def check_popup(before, after, frames, box):
    """系统允许渐显和渐隐，但已经呈现的行不应再次消失。"""
    start, end = (frame.crop(box).convert('L') for frame in (before, after))
    changed = ImageChops.difference(start, end).point(lambda p: 255 if p > 24 else 0)
    assert changed.getbbox(), '未采到下拉列表的可见变化'
    peak = 0
    for frame in frames:
        near = ImageChops.difference(frame.crop(box).convert('L'), end).point(lambda p: 255 if p < 12 else 0)
        progress = ImageStat.Stat(near, mask=changed).mean[0] / 255
        assert progress + .18 >= peak, '下拉列表出现回闪'
        peak = max(peak, progress)


def exercise(hwnd, move):
    """重复点击四个编辑框与下拉箭头，同时验证实际焦点、弹层显隐和地址文字。"""
    left, top, right, bottom = rect(hwnd)
    area = left+4, top+4, right-4, bottom-4
    combo = control(hwnd, 303)
    popup = address_list_window(combo)
    initial_index = send(combo, 0x0147, 0, 0)
    assert initial_index >= 0
    scale = user.GetDpiForWindow(hwnd) / 96
    x, y, r, b = rect(combo)
    label = relative((x+round(4*scale), y+round(2*scale), r-round(25*scale), b-round(2*scale)), area)

    def capture():
        c.windll.dwmapi.DwmFlush()
        return read_frame(hwnd, area, size=None, popup=popup)

    def settled():
        time.sleep(.25)
        return capture()

    before = settled()
    fields = (304, 306, 305, 307, 306, 304, 307, 305) * 2
    for field in fields:
        child = control(hwnd, field)
        click_control(child, move)
        frames = [capture() for _ in range(6)]
        assert focused_control(hwnd) == child, (field, '实际焦点未到达输入框')
        after = settled()
        check_frames(before, after, frames)
        before = after
    print(f'输入框实际点击 {len(fields)} 次，检查 {6*len(fields)} 帧', flush=True)

    reference = {}
    # 地址文字在展开和收起时相同。直接检查深色文字像素，能捕获只闪失一帧的当前值。
    def ink(frame):
        return sum(frame.crop(label).convert('L').histogram()[:145])

    normal_ink = ink(before)
    assert normal_ink > 20, '当前监听地址应可见'
    shadow_pad = round(16*scale)
    for opening in (True, False) * 8:
        click_control(combo, move, right_inset=round(12*scale))
        frames = [capture() for _ in range(10)]
        assert bool(user.IsWindowVisible(popup)) == opening
        assert bool(send(combo, 0x0157, 0, 0)) == opening  # CB_GETDROPPEDSTATE
        after = settled()
        if opening:
            box = relative(rect(popup), area)
            exterior = (box[0]-shadow_pad, box[1]-shadow_pad, box[2]+shadow_pad, box[3]+shadow_pad)
        check_frames(before, after, frames, exterior)
        check_popup(before, after, frames, box)
        assert all(ink(frame) >= normal_ink*.9 for frame in (*frames, after)), '监听地址文字闪失'
        assert local_peak(ImageChops.difference(reference.setdefault(opening, after), after)) <= 8
        assert send(combo, 0x0147, 0, 0) == initial_index
        before = after
    print('地址下拉框实际展开、收起 8 轮，检查 160 帧', flush=True)


def check(exe):
    """只操作本次进程。将目录框指向临时目录，退出时同步撤下托盘图标。"""
    configure_capture()
    user.WindowFromPoint.argtypes, user.WindowFromPoint.restype = [w.POINT], w.HWND
    with tempfile.TemporaryDirectory(prefix='pbsync-dav-mouse-') as tmp:
        process = subprocess.Popen([exe], env={**os.environ, 'LOCALAPPDATA': tmp})
        hwnd = None
        try:
            hwnd = wait('本次 WebDAV 窗体', lambda: window(process.pid, 'PBsyncWebDavWindow'))
            wait('设置页已显示', lambda: user.IsWindowVisible(hwnd) and control(hwnd, 307))
            assert read(hwnd, 309) == '已停止'
            write(hwnd, 305, tmp)
            left, top, right, bottom = rect(hwnd)
            with visible_test_window(hwnd, (right-left, bottom-top)):
                with test_pointer() as move:
                    exercise(hwnd, move)
                # 选中值的即时绘制也用于键盘导航，沿用原有的方向键、回车和取消验收。
                check_address_dropdown(hwnd)
            assert read(hwnd, 309) == '已停止'
        finally:
            if hwnd and process.poll() is None:
                user.PostMessageW(hwnd, 0x0111, 406, 0)  # “退出程序”，关闭窗口只会收起到托盘。
            try:
                process.wait(4)
            except subprocess.TimeoutExpired:
                process.terminate()
                process.wait(4)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--exe', type=Path, default=ROOT/'build/windows/PBsync-WebDAV.exe')
    check(parser.parse_args().exe.resolve())
