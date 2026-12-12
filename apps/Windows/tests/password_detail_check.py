"""用临时保险库验收详情页原生按钮、键盘菜单、锁定和窄窗口布局，预览仅含合成数据。"""
import argparse
from contextlib import contextmanager
import ctypes
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import os
from pathlib import Path
import subprocess
import tempfile
import threading
import time

from PIL import ImageGrab
from silent_sync_check import get_pixel
from vault_home_check import choose_path, client, command, control, find, rect, send, set_text, user, wait, window_for, window_text
from vault_home_check import capture_affinity, type_masked_password, verify_reveal_minimize
from webdav_clipboard_check import clipboard_text, private_desktop


def check_quiet_header(window):
    """只读取临时库窗口，确认页标题已绘制，标题下的空闲状态区没有解锁、库名或保存提示。"""
    dpi = user.GetDpiForWindow(window)
    px = lambda n: (n * dpi + 48) // 96
    user.RedrawWindow(window, None, None, 0x0181)
    frame = ImageGrab.grab(window=window).convert("RGB")

    def band(top, bottom):
        return frame.crop((px(234), px(top), px(425), px(bottom)))

    assert band(50, 88).getcolors(1) is None, "页标题应可见"
    if user.IsWindowVisible(control(window,104)):
        assert band(93, 116).getcolors(1) is not None, "收藏夹标题下不应重复提示"
    else:
        assert user.IsWindowVisible(control(window,103)), "密码库标题下应能直接搜索条目"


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


def wait_editor(window):
    """新增、编辑和双击都在主窗详情栏处理，取消和保存均可用。"""
    wait("详情栏编辑就绪",lambda: all(user.GetWindowLongW(control(window,i),-16)&0x10000000 for i in range(180,188)))
    assert user.IsWindowEnabled(window) and user.GetLastActivePopup(window)==window


def check_editor_footer(window):
    """新增和编辑的操作都紧跟备注，按键盘顺序由取消到保存，预留的错误行在其下方。"""
    notes,cancel,save,error=(rect(control(window,i)) for i in (184,187,186,189))
    assert notes[3]<cancel[1] and cancel[1::2]==save[1::2] and cancel[2]<save[0]
    assert notes[2]<save[2] and save[3]<error[1]<error[3]<=rect(window)[3]
    assert user.GetNextDlgTabItem(window,control(window,184),False)==control(window,187)
    assert user.GetNextDlgTabItem(window,control(window,187),False)==control(window,186)


def check_note_sizing(window):
    """验收自动折行、长文滚动及缩回；仅编辑临时备注，保留原始窗口与内容。"""
    edit=control(window,184)
    original=window_text(edit)
    left,top,right,bottom=rect(window)
    dpi=user.GetDpiForWindow(window)
    def replace(value):
        text=ctypes.create_unicode_buffer(value)
        send(edit,0x00b1,0,-1)  # EM_SETSEL
        send(edit,0x00c2,1,ctypes.addressof(text))  # EM_REPLACESEL，走真实编辑通知
    def height():
        r=rect(edit)
        return r[3]-r[1]
    def scrolling():
        return bool(user.GetWindowLongW(edit,-16)&0x00200000)
    compact=height()
    assert not scrolling()
    footer=rect(control(window,186))
    replace("备注")
    assert height()==compact and rect(control(window,186))==footer
    replace("备注自动换行"*15)
    wait("自动折行为多行",lambda:height()>compact)
    wide=height()
    assert user.MoveWindow(window,left,top,980*dpi//96,590*dpi//96,True)
    wait("窄窗按新行宽增长",lambda:height()>wide)
    replace("\r\n".join(f"第 {i} 行" for i in range(30)))
    wait("长备注显示滚动条",scrolling)
    check_editor_footer(window)
    send(edit,0x00b6,0,100)  # EM_LINESCROLL
    wait("长备注可滚至末尾",lambda:send(edit,0x00ce,0,0)>0)
    assert compact<height()<=compact*3
    assert window_text(edit).endswith("第 29 行")
    replace(original)
    wait("删短备注后收回",lambda:height()==compact and not scrolling())
    assert user.MoveWindow(window,left,top,right-left,bottom-top,True)
    assert window_text(edit)==original


def tooltip_count(owner):
    """枚举本窗口注册的原生提示项，无需移动用户的鼠标即可核对悬停行为。"""
    after=None
    count=0
    while tip:=user.FindWindowExW(None,after,"tooltips_class32",None):
        if user.GetWindow(tip,4)==owner:  # GW_OWNER
            count+=send(tip,0x040d,0,0)  # TTM_GETTOOLCOUNT
        after=tip
    return count


def open_generator(window,standalone=False):
    """首页、侧栏和字段入口打开同一工具，只有编辑入口可以写回密码。"""
    button=control(window,139 if standalone else 185)
    left,top,right,bottom=rect(button)
    assert right>left and (standalone or right-left==bottom-top)
    assert user.IsWindowEnabled(button)
    assert user.PostMessageW(button,0x00f5,0,0)
    form=window_for(window,"PBsyncForm")
    wait("生成工具就绪",lambda: user.GetWindowLongW(control(form,800),-16)&0x10000000 and not user.IsWindowEnabled(window))
    assert window_text(form)=="密码生成器" and window_text(control(form,1))==("复制密码" if standalone else "确认使用")
    assert bool(control(form,802))!=standalone
    assert tooltip_count(window)<=1, "主窗只允许解锁页原有的眼睛提示"
    assert tooltip_count(form)==0, "生成器图标无需悬停提示"
    assert not user.IsIconic(window)
    return form


def check_slider_drag(form):
    """检查原生滑块的实际拖动帧，读取轨道上下的像素，避免强制整窗重绘掩盖旧滑柄残影。"""
    track=control(form,805)
    left,top,right,bottom=rect(track)
    width,height=right-left,bottom-top
    dpi=user.GetDpiForWindow(track)
    px=lambda n:(n*dpi+48)//96
    user.RedrawWindow(track,None,None,0x0101)
    dc=user.GetDC(track)
    def colored_row(y):
        points=[]
        for x in range(width):
            color=get_pixel(dc,x,y)
            red,green=color&255,(color>>8)&255
            if green-red>15 and red<180:
                points.append(x)
        return points
    last_point=None
    try:
        rows=[y for y in range(height) if colored_row(y)]
        assert rows,"滑块应绘制可见的轨道和圆点"
        y=(rows[0]+rows[-1])//2
        def clean_center(value):
            send(track,0x0405,1,value)  # TBM_SETPOS
            send(form,0x0114,8,track)
            user.RedrawWindow(track,None,None,0x0101)
            tip=colored_row(y+px(4))
            return (tip[0]+tip[-1])//2
        # Windows 主题自行决定滑柄两端的内缩，指针抵达边缘时按实际可达中心比较。
        initial=send(track,0x0400,0,0)
        low,high=clean_center(8),clean_center(64)
        assert high-low>width*0.8
        start=clean_center(initial)
        position=lambda x:x | y<<16
        last_point=position(start)
        send(track,0x0201,1,last_point)
        # 连续向右、回拖至最左、再向右，每一段都要看得到正确长度和唯一圆形滑柄。
        for end in (width-1,0,width*2//3):
            step=px(4) if start<end else -px(4)
            for index,x in enumerate([*range(start,end,step),end]):
                last_point=position(x)
                send(track,0x0200,1,last_point)
                user.UpdateWindow(track)
                if index%4==0 or x==end:
                    for sample_y in (y-px(4),y+px(4)):
                        pixels=colored_row(sample_y)
                        assert pixels,"滑柄在拖动时消失"
                        assert pixels[-1]-pixels[0]<=px(15),f"拖至 {x} 时旧滑柄仍在 {pixels[0]} 至 {pixels[-1]} 之间"
                        expected=max(low,min(x,high))
                        assert abs((pixels[0]+pixels[-1])/2-expected)<=px(5),f"滑柄未跟随至 {expected}"
            length=send(track,0x0400,0,0)  # TBM_GETPOS
            assert window_text(control(form,804))==f"{length} 位" and len(window_text(control(form,800)))==length
            if end in (0,width-1):
                assert length==(8 if end==0 else 64)
            start=end
    finally:
        if last_point is not None:
            send(track,0x0202,0,last_point)
        user.ReleaseDC(track,dc)


def check_generator(window,preview_path=None):
    """切换长度与字符集时保留原草稿；取消不写入，确认只填密码，不提交条目。"""
    field=control(window,183)
    draft_length=send(field,0x000e,0,0)
    independent=open_generator(window,standalone=True)
    send(independent,0x0010,0,0)
    wait("独立工具返回原编辑器",lambda:not user.IsWindow(independent) and send(field,0x000e,0,0)==draft_length)
    form=open_generator(window)
    assert capture_affinity(form)==0
    value=lambda: window_text(control(form,800))
    first=value()
    assert len(first)==24 and send(field,0x000e,0,0)==draft_length
    refreshed=control(form,801)
    send(refreshed,0x00f5,0,0)
    assert value()!=first and len(value())==24
    if preview_path:
        preview_path.parent.mkdir(parents=True,exist_ok=True)
        user.RedrawWindow(form,None,None,0x0181)
        ImageGrab.grab(window=form).save(preview_path)
    track=control(form,805)
    for length in (64,8):
        send(track,0x0405,1,length)
        send(form,0x0114,8,track)
        assert len(value())==length and window_text(control(form,804))==f"{length} 位"
    # 只保留数字，最后一个字符集不能关闭。每次配置变化都应得到符合当前设置的预览。
    for role in (807,808,810):
        send(control(form,role),0x00f5,0,0)
    digits=value()
    assert len(digits)==8 and digits.isascii() and digits.isdigit()
    send(control(form,809),0x00f5,0,0)
    assert send(control(form,809),0x00f0,0,0)==1 and value()==digits
    # 滑块支持方向键，每按一次改变一位；只选符号时也必须可以生成和确认。
    send(track,0x0100,0x27,1)
    send(track,0x0101,0x27,1)
    assert len(value())==9 and window_text(control(form,804))=="9 位"
    send(control(form,810),0x00f5,0,0)
    send(control(form,809),0x00f5,0,0)
    assert len(value())==9 and all(c.isascii() and not c.isalnum() for c in value())
    assert user.PostMessageW(track,0x0100,0x1b,1)
    wait("Esc 只关闭生成工具",lambda: not user.IsWindow(form))
    assert send(field,0x000e,0,0)==draft_length
    send(control(window,188),0x00f5,0,0)
    assert window_text(field)=="example-only"
    send(control(window,188),0x00f5,0,0)
    form=open_generator(window)
    candidate=window_text(control(form,800))
    command(form,1)
    wait("确认回填",lambda: not user.IsWindow(form) and send(field,0x000e,0,0)==len(candidate))
    assert send(field,0x00d2,0,0) and user.IsWindowVisible(field)
    send(control(window,188),0x00f5,0,0)
    assert window_text(field)==candidate
    send(control(window,188),0x00f5,0,0)


def check_editor_eye(window, expected):
    """原生按钮应只切换密码框的显示；用合成密码对比画面，失活后仍保留编辑草稿。"""
    field, eye = control(window,183), control(window,188)
    x, y, _, _ = rect(window)
    left, top, right, bottom = rect(field)
    field_region = (left-x, top-y, right-x, bottom-y)
    def field_pixels():
        user.UpdateWindow(field)
        return ImageGrab.grab(window=window).crop(field_region).tobytes()

    masked = field_pixels()
    send(eye,0x00f5,0,0)
    assert not send(field,0x00d2,0,0) and window_text(field)==expected
    assert capture_affinity(window)==0 and user.IsWindowVisible(field) and not user.IsIconic(window)
    assert field_pixels()!=masked, "显隐按钮应实际绘制明文"
    send(eye,0x00f5,0,0)
    assert send(field,0x00d2,0,0) and capture_affinity(window)==0
    send(eye,0x00f5,0,0)
    send(window,0x0006,0,0)  # WM_ACTIVATE / WA_INACTIVE
    assert send(field,0x00d2,0,0) and send(field,0x000e,0,0)==len(expected)
    verify_reveal_minimize(window,183,188)


@contextmanager
def detail_client(exe,root,open_link=False):
    """验收版在独立桌面使用系统选址器，发布版则限于空闲的客户端会话。"""
    if exe.name.casefold()=="windowcheck.exe":
        os.environ["LOCALAPPDATA"]=root
        with private_desktop(exe,shell_dialogs=True) as (launch,exited):
            browser_window=None
            if open_link:
                # 新配置中的 Chromium 首次运行会停在欢迎页。预先打开隔离实例，系统仍通过默认关联分派链接。
                size=ctypes.c_ulong(32768)
                name=ctypes.create_unicode_buffer(size.value)
                result=ctypes.windll.shlwapi.AssocQueryStringW(0,2,"http","open",name,ctypes.byref(size))
                browser=Path(name.value)
                if result==0 and browser.name.lower() in ("chrome.exe","msedge.exe"):
                    vendor="Google/Chrome" if browser.name.lower()=="chrome.exe" else "Microsoft/Edge"
                    profile=Path(root)/vendor/"User Data"
                    proc=launch("--user-data-dir="+str(profile),"--no-first-run","--no-default-browser-check",
                                "--disable-background-mode","--disable-background-networking","--no-proxy-server",
                                "about:blank",program=browser)
                    browser_window=wait("隔离浏览器就绪",lambda:find(proc.pid,"Chrome_WidgetWin_1"))
            proc=launch()
            window=wait("隔离详情窗口",lambda:find(proc.pid,"PBsyncMainWindow"))
            try:
                yield window
            finally:
                user.PostMessageW(window,0x0010,0,0)
                if browser_window:
                    user.PostMessageW(browser_window,0x0010,0,0)
                exited(proc,0)
        return
    if user.FindWindowW("PBsyncMainWindow", None):
        raise RuntimeError("此验收需要空闲的客户端会话。")
    with client(exe,root) as window:
        yield window


def check_open_website(window):
    """显式选择时通过默认浏览器访问本机临时地址，以真实请求核对路径和查询串。"""
    path="/login/check?entry=sample"
    received=threading.Event()
    class Page(BaseHTTPRequestHandler):
        def do_GET(self):
            self.send_response(204)
            self.end_headers()
            if self.path==path:
                received.set()

        def log_message(self,*args):
            pass

    with ThreadingHTTPServer(("127.0.0.1",0),Page) as server:
        worker=threading.Thread(target=server.serve_forever,daemon=True)
        worker.start()
        try:
            command(window,110)
            wait_editor(window)
            set_text(control(window,181),f"http://127.0.0.1:{server.server_port}{path}")
            command(window,186)
            wait("网址可直接打开",lambda:user.IsWindowVisible(control(window,195)))
            command(window,195)
            assert received.wait(20),"默认浏览器未访问测试网页"
        finally:
            server.shutdown()
            worker.join()


def check(exe, preview,open_link=False):
    with tempfile.TemporaryDirectory(prefix="pbsync-detail-") as tmp, detail_client(exe,tmp,open_link) as window:
        visible = lambda i: bool(user.IsWindowVisible(control(window, i)))
        # 全新配置尚未选库，生成器也应直接可用。关闭只返回首页。
        wait("无保险库首页",lambda: visible(139) and visible(130))
        tool=open_generator(window,standalone=True)
        assert len(window_text(control(tool,800)))==24
        check_slider_drag(tool)
        if preview:
            preview.parent.mkdir(parents=True,exist_ok=True)
            user.RedrawWindow(tool,None,None,0x0181)
            ImageGrab.grab(window=tool).save(preview.with_stem(preview.stem+"-standalone"))
        send(tool,0x0010,0,0)
        wait("生成后仍未打开保险库",lambda: not user.IsWindow(tool) and visible(130) and not visible(180))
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
        tool=open_generator(window,standalone=True)
        send(tool,0x0010,0,0)
        wait("空库生成后不创建条目",lambda: not user.IsWindow(tool) and send(listing,0x018b,0,0)==0 and not visible(180))
        for count, (title, host, name, memo) in enumerate([
            ("项目文档", "docs.example.test", "editor", ""),
            ("团队邮箱", "mail.example.test", "design@example.test", "用于接收项目通知。"),
        ], 1):
            command(window, 106)
            wait_editor(window)
            check_editor_footer(window)
            # 空密码点眼睛也应保持可见；清空已显示的密码后，下一次输入从遮罩开始。
            send(window, 0x0111, 188, control(window, 188))
            type_masked_password(window,183,"example-only")
            if count == 1:
                check_editor_eye(window,"example-only")
                send(control(window,188),0x00f5,0,0)
                set_text(control(window,183),"")
                type_masked_password(window,183,"example-only")
            else:
                check_generator(window,preview.with_stem(preview.stem+"-generator") if preview else None)
            for i, value in ((180,title),(181,"https://" + host),(182,name),(184,memo)):
                set_text(control(window,i),value)
            command(window, 186)
            wait("保存登录条目", lambda: not visible(180) and send(listing, 0x018b, 0, 0) == count)
        assert visible(110) and visible(137) and visible(115) and not visible(111) and not visible(133)
        dpi = user.GetDpiForWindow(window)
        px = lambda n: (n * dpi + 48) // 96
        for width in (980, 1160):
            left, top, _, _ = rect(window)
            assert user.MoveWindow(window, left, top, px(width), px(742), True)
            edit, more, eye = (rect(control(window, i)) for i in (110, 137, 115))
            assert not control(window,190), "标题没有复制入口"
            for i in (106,107,110,137):
                x,y,right,bottom=rect(control(window,i))
                assert right-x==bottom-y and right>x
            assert window_text(control(window,106))=="新增密码" and window_text(control(window,195))=="打开网址"
            assert edit[1::2] == more[1::2] and edit[2] + px(7) <= more[0]
            assert rect(control(window,103))[2]<rect(control(window,195))[0]
            assert rect(control(window,106))[3]<rect(control(window,103))[1]
            assert len({rect(control(window,i))[0] for i in (191,192,193,194)})==1
            assert eye[1] > more[3] and eye[2] <= more[2] and eye[2] - eye[0] >= px(36)
        assert window_text(control(window, 115)) == "显示密码"
        # 等待新增行的动画结束后保存详情预览。
        time.sleep(0.3)
        if preview:
            preview.parent.mkdir(parents=True, exist_ok=True)
            user.RedrawWindow(window, None, None, 0x0181)
            ImageGrab.grab(window=window).save(preview)
        command(window,110)
        wait_editor(window)
        assert window_text(control(window,180))=="团队邮箱"
        check_note_sizing(window)
        check_editor_footer(window)
        if preview:
            user.RedrawWindow(window,None,None,0x0181)
            ImageGrab.grab(window=window).save(preview.with_stem(preview.stem+"-editor"))
        set_text(control(window,180),"改名后的邮箱")
        type_masked_password(window,183,"edited-example")
        check_editor_eye(window,"edited-example")
        command(window,186)
        wait("编辑已保存",lambda: not visible(180) and visible(110))
        check_quiet_header(window)
        # 双击沿用当前选中项。取消后直接操作右侧眼睛，可发现详情被提前清空的回归。
        assert user.PostMessageW(window, 0x0111, 105 | (2 << 16), listing)
        wait_editor(window)
        assert window_text(control(window,180))=="改名后的邮箱"
        assert user.PostMessageW(control(window,180),0x0100,0x1b,1)
        wait("双击编辑取消后返回详情",lambda: not visible(180) and visible(115))
        if open_link:
            check_open_website(window)
        # 走原生眼睛按钮的点击通知；详情可查看、收起且可捕获，窗口不应随显隐操作消失。
        eye=control(window,115)
        win_x,win_y,_,_=rect(window)
        eye_x,row_top,_,row_bottom=rect(eye)
        value_region=(rect(control(window,195))[0]-win_x,row_top-win_y,eye_x-win_x,row_bottom-win_y)
        def password_pixels():
            # 只对比合成条目的值区，排除眼睛本身的图标变化，不保存明文截图。
            user.UpdateWindow(window)
            return ImageGrab.grab(window=window).crop(value_region).tobytes()
        masked=password_pixels()
        for label in ("隐藏密码","显示密码","隐藏密码"):
            send(eye,0x00f5,0,0)  # BM_CLICK
            assert window_text(eye)==label and capture_affinity(window)==0
            assert user.IsWindowVisible(eye) and not user.IsIconic(window)
            assert (password_pixels()==masked)==(label=="显示密码"), "密码值区应在明文和圆点之间切换"
        send(window,0x0006,0,0)
        assert window_text(eye)=="显示密码"
        send(eye,0x00f5,0,0)
        send(window,0x0112,0xf020,0)
        wait("详情最小化",lambda: user.IsIconic(window))
        send(window,0x0112,0xf120,0)
        wait("详情还原",lambda: not user.IsIconic(window) and user.IsWindowVisible(eye))
        assert window_text(eye)=="显示密码" and capture_affinity(window)==0
        send(eye,0x00f5,0,0)
        assert window_text(eye)=="隐藏密码"
        other = 1 - send(listing, 0x0188, 0, 0)
        assert send(listing, 0x0186, other, 0) == other
        send(window, 0x0111, 105 | (1 << 16), listing)
        assert window_text(control(window, 115)) == "显示密码" and capture_affinity(window)==0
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


def check_private_actions(exe,seed):
    """在独立窗口站验收复制、生成、取消和锁定，剪贴板及库均只含合成内容。"""
    with tempfile.TemporaryDirectory(prefix="pbsync-login-") as tmp:
        root=Path(tmp)
        subprocess.run([seed,root],check=True,stdout=subprocess.DEVNULL)
        profile=root/"PBsync"
        profile.mkdir(exist_ok=True)
        (profile/"last-location").write_text(str(root/"中文保险库.pbsync"),encoding="utf-8")
        os.environ["LOCALAPPDATA"]=tmp
        with private_desktop(exe) as (launch,exited):
            proc=launch()
            window=wait("密码库测试窗口",lambda:find(proc.pid,"PBsyncMainWindow"))
            user.ShowWindow(window,5)
            user.MoveWindow(window,0,0,980,590,True)
            # 私有窗口站不连接用户桌面，通过控件自身的 WS_VISIBLE 核对实际布置的字段。
            visible=lambda i: bool(user.GetWindowLongW(control(window,i),-16)&0x10000000)
            wait("临时库解锁",lambda:visible(131))
            tool=open_generator(window,standalone=True)
            candidate=window_text(control(tool,800))
            # 在私有窗口站锁住剪贴板模拟复制失败；重试使用同一候选，不需要解锁。
            assert user.OpenClipboard(None)
            try:
                send(control(tool,1),0x00f5,0,0)
                assert window_text(control(tool,811))=="复制失败，请重试"
                assert window_text(control(tool,800))==candidate
            finally:
                user.CloseClipboard()
            send(control(tool,1),0x00f5,0,0)
            assert clipboard_text()==candidate and window_text(control(tool,1))=="已复制"
            assert not window_text(control(tool,811))
            assert user.IsClipboardFormatAvailable(user.RegisterClipboardFormatW("ExcludeClipboardContentFromMonitorProcessing"))
            # 在测试进程自己的原生文本框粘贴，验证外部应用可以接收内容；整个过程使用隔离剪贴板。
            user.CreateWindowExW.restype=ctypes.c_void_p
            # 单行接收框允许水平滚动，候选密码超过可见宽度时也能完整粘贴。
            receiver=user.CreateWindowExW(0,"EDIT","",0x80000080,0,0,180,32,None,None,None,None)
            assert receiver
            try:
                send(receiver,0x0302,0,0)
                assert window_text(receiver)==candidate
            finally:
                user.DestroyWindow(receiver)
            send(control(tool,801),0x00f5,0,0)
            assert window_text(control(tool,800))!=candidate and window_text(control(tool,1))=="复制密码"
            send(tool,0x0010,0,0)
            wait("退出独立生成器仍锁定",lambda:not user.IsWindow(tool) and visible(131))
            set_text(control(window,131),"测试口令")
            command(window,106)
            wait("已解锁",lambda:visible(107))
            command(window,101)
            wait("密码详情",lambda:visible(110))
            command(window,106)
            wait_editor(window)
            before=rect(control(window,186))
            command(window,186)
            wait("标题必填且留在详情栏",lambda:visible(180) and window_text(control(window,189))=="请输入条目标题。")
            assert rect(control(window,186))==before
            for i,value in ((180,"测试条目"),(181,"sample.example"),(182,"test-user"),(184,"多行\r\n备注")):
                set_text(control(window,i),value)
            assert not window_text(control(window,189))
            command(window,185)
            form=window_for(window,"PBsyncForm")
            generated=wait("生成预览",lambda:window_text(control(form,800)))
            send(control(form,802),0x00f5,0,0)
            assert clipboard_text()==generated and user.IsClipboardFormatAvailable(user.RegisterClipboardFormatW("ExcludeClipboardContentFromMonitorProcessing"))
            assert not send(control(window,183),0x000e,0,0)
            command(form,1)
            wait("确认使用但尚未保存",lambda: not user.IsWindow(form) and send(control(window,183),0x000e,0,0)==24)
            command(window,186)
            wait("直接打开网站与逐项复制",lambda:visible(195) and visible(194))
            for id,value in ((191,"sample.example"),(192,"test-user"),(194,"多行\r\n备注")):
                send(window,0x0111,id,control(window,id))
                wait(window_text(control(window,id)),lambda:clipboard_text()==value)
            send(control(window,193),0x00f5,0,0)  # 点击密码行相邻的复制按钮不切换显隐。
            wait("密码已复制",lambda:clipboard_text()==generated)
            assert any(c.islower() for c in generated) and any(c.isupper() for c in generated)
            assert any(c.isdigit() for c in generated) and any(not c.isalnum() for c in generated)
            assert user.IsClipboardFormatAvailable(user.RegisterClipboardFormatW("ExcludeClipboardContentFromMonitorProcessing"))
            assert window_text(control(window,115))=="显示密码"
            assert visible(115) and not user.IsIconic(window)
            command(window,110)
            wait_editor(window)
            form=open_generator(window)
            send(form,0x0010,0,0)
            wait("关闭工具保留编辑",lambda:not user.IsWindow(form) and visible(183))
            command(window,187)
            wait("取消编辑",lambda:visible(193))
            send(window,0x0111,192,control(window,192))
            wait("复制用户名",lambda:clipboard_text()=="test-user")
            send(window,0x0111,193,control(window,193))
            wait("取消保留原密码",lambda:clipboard_text()==generated)
            command(window,110)
            wait_editor(window)
            set_text(control(window,181),"file:///C:/example.txt")
            set_text(control(window,183),"")
            command(window,186)
            wait("无效网页仅可复制，空密码没有复制和显隐动作",lambda:visible(191) and not any(visible(i) for i in (115,193,195)))
            command(window,110)
            wait_editor(window)
            generator=open_generator(window)
            send(window,0x02b1,7,0)
            wait("锁定清空草稿并关闭生成预览",lambda:visible(131) and not visible(180) and not user.IsWindow(generator))
            assert not send(control(window,183),0x000e,0,0) and not send(control(window,183),0x00c6,0,0)
            user.PostMessageW(window,0x0010,0,0)
            exited(proc,0)
    print("Inline login editing, private clipboard, password generation and link actions passed")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--exe", type=Path, default=Path("build/windows/PBsync.exe"))
    parser.add_argument("--preview", type=Path)
    parser.add_argument("--private-actions",action="store_true",help="在隔离窗口站验证登录条目操作")
    parser.add_argument("--open-link",action="store_true",help="用默认浏览器访问一次本机测试网页")
    parser.add_argument("--seed",type=Path,default=Path("build/windows/UnifiedVaultCheck.exe"))
    args = parser.parse_args()
    if args.private_actions:
        check_private_actions(args.exe.resolve(),args.seed.resolve())
    else:
        check(args.exe.resolve(), args.preview,args.open_link)
