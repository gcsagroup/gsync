"""用临时合成库和实际 Windows 客户端验证收藏目录的折叠、导航与搜索定位。"""
import ctypes as c
from ctypes import wintypes as w
import os
from pathlib import Path
import subprocess
import tempfile

from silent_sync_check import Fixture, ROOT, command, control, find, password, screen_point, send, set_text, user, wait


def make_tree(profile):
    """在示例目录下建立三级路径，并加入可独立折叠的兄弟分支。"""
    fixture = Fixture(profile / 'PBsync/bookmarks.pbsync', 'bookmarks')
    parent = next(row['item'] for row in fixture.revisions if row['item']['kind'] == 'folder')
    parent['title'] = '一级目录'
    child = fixture.add('二级目录')['item']
    child.update(kind='folder', urls=[], parentID=parent['id'])
    leaf = fixture.add('三级目录')['item']
    leaf.update(kind='folder', urls=[], parentID=child['id'])
    fixture.add('目录内的书签')['item']['parentID'] = leaf['id']
    sibling = fixture.add('旁支')['item']
    sibling.update(kind='folder', urls=[])
    fixture.add('旁支子目录')['item'].update(kind='folder', urls=[], parentID=sibling['id'])
    fixture.publish()


def check_tree(hwnd, pid):
    """区分箭头、名称和叶节点，核对侧栏选中项、右侧内容与编辑框中的完整目录。"""
    tree, items = control(hwnd, 104), control(hwnd, 105)
    dpi = user.GetDpiForWindow(tree)

    def labels(listing):
        result = []
        for index in range(send(listing, 0x018b, 0, 0)):  # LB_GETCOUNT
            text = c.create_unicode_buffer(send(listing, 0x018a, index, 0) + 1)
            send(listing, 0x0189, index, c.addressof(text))
            result.append(text.value)
        return result

    def selected():
        index = send(tree, 0x0188, 0, 0)
        return labels(tree)[index] if index >= 0 else None

    def click(listing, name, x, double=False):
        row = w.RECT()
        index = labels(listing).index(name)
        assert send(listing, 0x0198, index, c.addressof(row)) != -1  # LB_GETITEMRECT
        point = screen_point((x * dpi + 48) // 96, (row.top + row.bottom) // 2)
        for message in ((0x0201, 0x0203) if double else (0x0201,)):
            send(listing, message, 1, point)
            send(listing, 0x0202, 0, point)

    def arrow(key, condition):
        assert user.PostMessageW(tree, 0x0100, key, 1)
        assert user.PostMessageW(tree, 0x0101, key, 1)
        wait('目录方向键', condition)

    initial = labels(tree)
    assert initial == ['收藏夹栏', '一级目录', '二级目录', '三级目录', '旁支', '旁支子目录', '其他收藏夹']
    original_items = labels(items)
    # 收起旁支和未选中的目录时仍停留在根目录。双击箭头只切换一次。
    click(tree, '旁支', 25)
    click(tree, '一级目录', 25, double=True)
    assert labels(tree) == ['收藏夹栏', '一级目录', '旁支', '其他收藏夹']
    assert selected() == '收藏夹栏' and labels(items) == original_items

    click(tree, '一级目录', 100)
    assert selected() == '一级目录' and labels(items) == ['二级目录'] and '二级目录' not in labels(tree)
    click(tree, '一级目录', 100, double=True)
    assert '三级目录' in labels(tree) and '旁支子目录' not in labels(tree)
    click(tree, '三级目录', 51)  # 叶目录没有箭头，点同一位置正常选中该行。
    assert selected() == '三级目录' and labels(items) == ['目录内的书签']
    arrow(0x25, lambda: selected() == '二级目录')
    arrow(0x27, lambda: selected() == '三级目录')
    click(tree, '一级目录', 25)
    assert selected() == '一级目录' and labels(items) == ['二级目录']

    # 展开与进入子目录是两个操作。收起再展开上级时，子分支保留自己的折叠状态。
    arrow(0x27, lambda: '二级目录' in labels(tree) and selected() == '一级目录')
    arrow(0x27, lambda: selected() == '二级目录')
    arrow(0x25, lambda: '三级目录' not in labels(tree) and selected() == '二级目录')
    arrow(0x25, lambda: selected() == '一级目录')
    click(tree, '一级目录', 25)
    click(tree, '一级目录', 25)
    assert '二级目录' in labels(tree) and '三级目录' not in labels(tree)

    # 搜索进入隐藏目录会展开祖先，保持兄弟分支收起。重建页面后也应保留这一状态。
    click(tree, '收藏夹栏', 12)
    set_text(control(hwnd, 103), '三级目录')
    assert labels(items) == ['三级目录']
    click(items, '三级目录', 80, double=True)
    assert selected() == '三级目录' and labels(items) == ['目录内的书签'] and '旁支子目录' not in labels(tree)
    command(hwnd, 102)
    wait('切换到同步页', lambda: not user.IsWindowVisible(tree))
    command(hwnd, 100)
    wait('返回目录', lambda: user.IsWindowVisible(tree))
    assert selected() == '三级目录' and '旁支子目录' not in labels(tree)

    command(hwnd, 109)
    dialog = wait('新建目录表单', lambda: find(pid, 'PBsyncForm'))
    assert send(control(dialog, 502), 0x0146, 0, 0) == len(initial), '折叠后仍可选用所有目录作为目标'
    command(dialog, 2)
    wait('关闭表单', lambda: not user.IsWindow(dialog))

    # 重新解锁属于新会话，应恢复完整目录。
    command(hwnd, 107)
    wait('锁定收藏库', lambda: not user.IsWindowVisible(tree))
    command(hwnd, 106)
    unlock = wait('重新解锁', lambda: find(pid, 'PBsyncForm'))
    set_text(control(unlock, 500), password)
    command(unlock, 1)
    wait('恢复目录', lambda: user.IsWindowVisible(tree))
    assert labels(tree) == initial and selected() == '收藏夹栏'


def check(exe, profile):
    """仅解锁测试进程的合成收藏库，退出后由调用方删除临时配置。"""
    make_tree(profile)
    app = subprocess.Popen([exe], env=dict(os.environ, LOCALAPPDATA=str(profile)))
    try:
        hwnd = wait('测试主窗口', lambda: find(app.pid, 'PBsyncMainWindow'))
        command(hwnd, 106)
        dialog = wait('解锁临时收藏库', lambda: find(app.pid, 'PBsyncForm'))
        set_text(control(dialog, 500), password)
        command(dialog, 1)
        wait('显示收藏目录', lambda: user.IsWindowVisible(control(hwnd, 104)) and user.IsWindowEnabled(control(hwnd, 104)))
        check_tree(hwnd, app.pid)
    finally:
        if hwnd := find(app.pid, 'PBsyncMainWindow'):
            user.PostMessageW(hwnd, 0x0010, 0, 0)
        try:
            app.wait(3)
        except subprocess.TimeoutExpired:
            app.terminate()
            app.wait(5)


if __name__ == '__main__':
    with tempfile.TemporaryDirectory() as directory:
        check(ROOT / 'build/windows/PBsync.exe', Path(directory))
    print('收藏目录分支、方向键、搜索定位与编辑目标检查通过')
