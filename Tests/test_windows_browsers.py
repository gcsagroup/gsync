"""从源码组装并加载三个独立扩展，校验身份白名单以及安装到首次书签合并的后台流程。"""
import base64
import hashlib
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'scripts'))
from windows_browser_resources import write_browser_resources


class WindowsBrowsers(unittest.TestCase):
    def test_install_and_sync(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            identities = set()
            for bundle in write_browser_resources(root):
                channel = bundle.stem.removeprefix('browser-')
                with self.subTest(channel=channel):
                    package = json.loads(bundle.read_text(encoding='utf-8'))
                    manifest = json.loads(package['files']['manifest.json'])
                    # 检查真正写入内置包的清单与弹窗，各浏览器显示同一品牌且仍可辨别渠道。
                    title = {'edge':'Edge','chrome':'Chrome','firefox':'Firefox'}[channel]
                    self.assertEqual(manifest['name'], f'Gsync 保险库 · {title}')
                    self.assertIn('<title>Gsync 保险库</title>', package['files']['popup.html'])
                    # 可见名称与客户端一致，保留旧模式值以复用已有的连接设置。
                    self.assertIn('<option value="webdav">连接服务器</option>', package['files']['popup.html'])
                    self.assertIn('服务器地址', package['files']['popup.html'])
                    self.assertNotIn('WebDAV', manifest['description'])
                    # 清单和图像字节都来自同一套品牌资源，浏览器按实际尺寸选用图层。
                    self.assertEqual(manifest['action']['default_icon'], manifest['icons'])
                    self.assertEqual(set(manifest['icons']), {'16', '32', '48', '128'})
                    self.assertTrue(set(manifest['icons'].values()) <= package['files'].keys())
                    if channel == 'firefox':
                        identity = manifest['browser_specific_settings']['gecko']['id']
                        self.assertEqual(manifest['background']['scripts'], ['background.mjs'])
                    else:
                        digest = hashlib.sha256(base64.b64decode(manifest['key'])).hexdigest()[:32]
                        identity = 'chrome-extension://' + ''.join(chr(97 + int(c, 16)) for c in digest) + '/'
                        self.assertEqual(manifest['background']['service_worker'], 'background.mjs')
                    self.assertEqual(package['identity'], identity)
                    identities.add(identity)
                    # 填充只能操作用户激活的网页；目标服务和自动填充网站分别按主机申请。
                    self.assertEqual(set(manifest['permissions']),
                                     {'bookmarks','storage','alarms','nativeMessaging','activeTab','scripting'})
                    self.assertFalse(manifest.get('host_permissions'))
                    # 重连走本机认证回执，不能为桌面跳转公开扩展页面或邀请文件。
                    self.assertFalse(manifest.get('web_accessible_resources'))
                    self.assertEqual(set(manifest['optional_host_permissions']),{'https://*/*','http://*/*'})
                    self.assertIn('remote-lookup.mjs',package['files'])
                    directory = root / channel
                    directory.mkdir()
                    for name, content in package['files'].items():
                        if name in manifest['icons'].values():
                            data = base64.b64decode(content, validate=True)
                            self.assertEqual(data, (ROOT/'extensions/browser/icons'/name).read_bytes())
                            (directory/name).write_bytes(data)
                        else:
                            (directory / name).write_text(content, encoding='utf-8')
                    subprocess.run(['node', str(ROOT / 'apps/Windows/tests/browser_connection_check.mjs'),
                                    str(directory), channel], check=True, timeout=20)
                    subprocess.run(['node', str(ROOT / 'apps/Windows/tests/browser_credentials_check.mjs'),
                                    str(directory)], check=True, timeout=20)
            self.assertEqual(len(identities), 3)
