"""用合成保险库启动实际 Windows 客户端，检查三个按钮及对应浏览器宿主的加密消息往返。"""
import base64
import ctypes
import json
import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import time
import uuid

from cryptography.hazmat.primitives.ciphers.aead import AESGCM
from silent_sync_check import (ROOT, command, control, find, password, send, set_text,
                               user, verify_sync_view, wait)


def native(exe, env, args, channel, key, command_name, enroll=False, **body):
    """通过生产 EXE 的标准输入输出调用宿主，校验请求关联和响应方向；测试密钥仅驻留内存。"""
    request_id, issued = str(uuid.uuid4()), int(time.time())
    context = lambda direction: f'PBsync-bridge|1|{direction}|{request_id}|{issued}'.encode()
    iv = os.urandom(12)
    payload = json.dumps(dict(command=command_name, installationId=str(uuid.uuid4()), **body)).encode()
    cipher = AESGCM(key)
    sealed = iv + cipher.encrypt(iv, payload, context('req'))
    wire = json.dumps(dict(id=request_id, issuedAt=issued, channel=channel, enroll=enroll,
                           sealed=base64.b64encode(sealed).decode())).encode()
    result = subprocess.run([exe, *args], env=env, input=struct.pack('<I', len(wire)) + wire,
                            stdout=subprocess.PIPE, check=True, timeout=10).stdout
    assert struct.unpack('<I', result[:4])[0] == len(result) - 4
    response = json.loads(result[4:])
    if 'error' in response:
        return response
    assert (response['id'], response['issuedAt']) == (request_id, issued)
    blob = base64.b64decode(response['sealed'])
    return json.loads(cipher.decrypt(blob[:12], blob[12:], context('resp')))


def run(exe, temp):
    root = temp / 'Gsync'
    root.mkdir()
    # 与客户端共用当前统一库格式。一次性测试密钥仅通过管道读取，不写入测试目录或日志。
    keys = json.loads(subprocess.check_output([exe.with_name('VaultCheck.exe'), '--browser-setup', root, '--test-keys']))
    (root / 'last-location').write_text(str(root / 'bookmarks.gsync'), encoding='utf-8')
    # 入口可用性依赖本地安装。只为临时用户目录提供占位文件，验收不启动任何浏览器。
    for relative in ('Microsoft/Edge/Application/msedge.exe', 'Google/Chrome/Application/chrome.exe',
                     'Mozilla Firefox/firefox.exe'):
        path = temp / relative
        path.parent.mkdir(parents=True, exist_ok=True)
        path.touch()
    env = dict(os.environ, LOCALAPPDATA=str(temp))
    app = subprocess.Popen([exe], env=env)
    try:
        hwnd = wait('隔离客户端', lambda: find(app.pid, 'GsyncMainWindow'))
        verify_sync_view(hwnd)
        buttons = (124, 128, 129)
        assert all(not user.IsWindowEnabled(control(hwnd, button)) for button in buttons)
        set_text(control(hwnd, 131), password)
        command(hwnd, 106)
        wait('解锁合成收藏夹', lambda: user.IsWindowVisible(control(hwnd, 104)))
        command(hwnd, 102)
        wait('三个浏览器入口可用', lambda: all(user.IsWindowEnabled(control(hwnd, button)) and
                                         user.IsWindowVisible(control(hwnd, button)) for button in buttons))
        for channel, button in zip(('edge', 'chrome', 'firefox'), buttons):
            caption = ctypes.create_unicode_buffer(64)
            user.GetWindowTextW(control(hwnd, button), caption, len(caption))
            assert caption.value == '连接 ' + {'edge':'Edge', 'chrome':'Chrome', 'firefox':'Firefox'}[channel]
            metadata = json.loads((exe.parent / f'browser-{channel}.json').read_text(encoding='utf-8'))
            args = [metadata['identity']] if channel != 'firefox' else [str(root / 'host.json'), metadata['identity']]
            key = base64.b64decode(keys[channel], validate=True)
            response = native(exe, env, args, channel, key, 'bookmarks.pull')
            assert response['ok']
            entries = response['payload']['items']
            roots = {entry['title']: entry['id'] for entry in entries if entry['parentID'] is None}
            assert set(roots) == {'收藏夹栏', '其他收藏夹'}
            assert sum(entry['parentID'] == roots['收藏夹栏'] for entry in entries) == 24
            assert native(exe, env, args, channel, key, 'browser.synced')['ok']
            assert 'error' in native(exe, env, args, channel, key, 'browser.enroll', enroll=True)
            other = 'chrome' if channel == 'edge' else 'edge'
            assert 'error' in native(exe, env, args, other, key, 'bookmarks.pull')
        # 模拟旧扩展把示例放在“其他书签”后只改名。显式移动才能改掉宿主中的父目录。
        original = next(row for row in entries if row['kind'] == 'bookmark')
        stale = dict(original, parentID=roots['其他收藏夹'])
        renamed = dict(stale, title='改名后仍在工具栏')
        def apply(update, baseline):
            result = native(exe, env, args, channel, key, 'bookmarks.apply', items=[update],
                            deleted=[], baselines={update['id']: baseline})
            assert result['ok'], result
            return next(row for row in result['payload']['items'] if row['id'] == update['id'])
        current = apply(renamed, stale)
        assert current['title'] == renamed['title'] and current['parentID'] == roots['收藏夹栏']
        assert apply(dict(current, parentID=roots['其他收藏夹']), current)['parentID'] == roots['其他收藏夹']
        send(hwnd, 0x02b1, 7, 0)
        assert 'error' in native(exe, env, args, channel, key, 'bookmarks.pull')
        print('Three independent buttons, native host round trips and lock rejection passed')
    finally:
        if hwnd := find(app.pid, 'GsyncMainWindow'):
            user.PostMessageW(hwnd, 0x0010, 0, 0)
        try:
            app.wait(5)
        except subprocess.TimeoutExpired:
            app.terminate()
            app.wait(5)


if __name__ == '__main__':
    binary = Path(sys.argv[1]).resolve() if len(sys.argv) > 1 else ROOT / 'build/windows/Gsync.exe'
    with tempfile.TemporaryDirectory() as directory:
        run(binary, Path(directory))
