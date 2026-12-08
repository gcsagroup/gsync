"""用合成保险库启动实际 Windows 客户端，检查三个按钮及对应浏览器宿主的加密消息往返。"""
import base64
import ctypes
import hashlib
import hmac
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
from silent_sync_check import (Fixture, ROOT, command, control, find, password, send, set_text,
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
    root = temp / 'PBsync'
    fixture = Fixture(root / 'seed/space.pbsync', 'bookmarks')
    # 原生测试准备独立授权，并验证邀请过期/锁定。真实浏览器注册表和日常配置不参与。
    subprocess.run([exe.with_name('VaultCheck.exe'), '--browser-setup', root], check=True)
    env = dict(os.environ, LOCALAPPDATA=str(temp))
    app = subprocess.Popen([exe], env=env)
    try:
        hwnd = wait('隔离客户端', lambda: find(app.pid, 'PBsyncMainWindow'))
        verify_sync_view(hwnd)
        buttons = (124, 128, 129)
        assert all(not user.IsWindowEnabled(control(hwnd, button)) for button in buttons)
        command(hwnd, 100)
        command(hwnd, 106)
        form = wait('解锁合成收藏夹', lambda: find(app.pid, 'PBsyncForm'))
        set_text(control(form, 500), password)
        command(form, 1)
        wait('显示合成条目', lambda: send(control(hwnd, 105), 0x018B, 0, 0) == 24)
        command(hwnd, 102)
        wait('三个浏览器入口可用', lambda: all(user.IsWindowEnabled(control(hwnd, button)) and
                                         user.IsWindowVisible(control(hwnd, button)) for button in buttons))
        device = (root / 'device-id').read_bytes().lower()
        for channel, button in zip(('edge', 'chrome', 'firefox'), buttons):
            caption = ctypes.create_unicode_buffer(64)
            user.GetWindowTextW(control(hwnd, button), caption, len(caption))
            assert caption.value == '连接 ' + {'edge':'Edge', 'chrome':'Chrome', 'firefox':'Firefox'}[channel]
            metadata = json.loads((exe.parent / f'browser-{channel}.json').read_text(encoding='utf-8'))
            args = [metadata['identity']] if channel != 'firefox' else [str(root / 'host.json'), metadata['identity']]
            key = hmac.digest(fixture.key, fixture.prefix + f'browser-pairing-{channel}|'.encode() + device, hashlib.sha256)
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
        if hwnd := find(app.pid, 'PBsyncMainWindow'):
            user.PostMessageW(hwnd, 0x0010, 0, 0)
        try:
            app.wait(5)
        except subprocess.TimeoutExpired:
            app.terminate()
            app.wait(5)


if __name__ == '__main__':
    binary = Path(sys.argv[1]).resolve() if len(sys.argv) > 1 else ROOT / 'build/windows/PBsync.exe'
    with tempfile.TemporaryDirectory() as directory:
        run(binary, Path(directory))
