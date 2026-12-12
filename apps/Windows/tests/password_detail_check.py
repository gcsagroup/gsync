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


def wait_editor(window):
    """新增、编辑和双击都在主窗详情栏处理，取消和保存均可用。"""
    wait("详情栏编辑就绪",lambda: all(user.GetWindowLongW(control(window,i),-16)&0x10000000 for i in range(180,188)))
    assert user.IsWindowEnabled(window) and user.GetLastActivePopup(window)==window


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
            wait_editor(window)
            # 空密码点眼睛也应保持可见；清空已显示的密码后，下一次输入从遮罩开始。
            send(window, 0x0111, 188, control(window, 188))
            type_masked_password(window,183,"example-only")
            if count == 1:
                command(window,188)
                wait("新增密码已显式显示",lambda: capture_affinity(window)==0x11)
                set_text(control(window,183),"")
                type_masked_password(window,183,"example-only")
                verify_reveal_minimize(window,183,188)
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
            assert edit[1::2] == more[1::2] and edit[2] + px(7) <= more[0]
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
        if preview:
            user.RedrawWindow(window,None,None,0x0181)
            ImageGrab.grab(window=window).save(preview.with_stem(preview.stem+"-editor"))
        set_text(control(window,180),"改名后的邮箱")
        type_masked_password(window,183,"edited-example")
        verify_reveal_minimize(window,183,188)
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
        # 明文只属于当前选中项，切换条目后图标和辅助功能动作必须一起复位。
        command(window, 115)
        wait("已展开", lambda: window_text(control(window, 115)) == "隐藏密码")
        assert capture_affinity(window)==0x11
        send(window,0x0006,0,0)
        assert window_text(control(window,115))=="显示密码" and capture_affinity(window)==0
        command(window,115)
        wait("重新展开",lambda: capture_affinity(window)==0x11)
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
            set_text(control(window,131),"测试口令")
            command(window,106)
            wait("已解锁",lambda:visible(107))
            command(window,101)
            wait("密码详情",lambda:visible(110))
            command(window,106)
            wait_editor(window)
            command(window,186)
            wait("标题必填且留在详情栏",lambda:visible(180) and window_text(control(window,189))=="请输入条目标题。")
            for i,value in ((180,"测试条目"),(181,"sample.example"),(182,"test-user"),(184,"多行\r\n备注")):
                set_text(control(window,i),value)
            assert not window_text(control(window,189))
            command(window,185)
            wait("生成 24 位密码",lambda: send(control(window,183),0x000e,0,0)==24)
            command(window,186)
            wait("直接打开网站与逐项复制",lambda:visible(195) and visible(194))
            for id,value in ((190,"测试条目"),(191,"sample.example"),(192,"test-user"),(194,"多行\r\n备注")):
                send(window,0x0111,id,control(window,id))
                wait(window_text(control(window,id)),lambda:clipboard_text()==value)
            send(window,0x0111,193,control(window,193))
            generated=wait("密码已复制",lambda:(s if len(s:=clipboard_text())==24 else None))
            assert any(c.islower() for c in generated) and any(c.isupper() for c in generated)
            assert any(c.isdigit() for c in generated) and any(c in "-_" for c in generated)
            assert user.IsClipboardFormatAvailable(user.RegisterClipboardFormatW("ExcludeClipboardContentFromMonitorProcessing"))
            assert window_text(control(window,115))=="显示密码"
            command(window,110)
            wait_editor(window)
            command(window,185)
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
            send(window,0x02b1,7,0)
            wait("锁定清空草稿",lambda:visible(131) and not visible(180))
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
