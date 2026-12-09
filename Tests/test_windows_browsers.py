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
                    self.assertTrue(manifest['name'].startswith('Gsync 书签'))
                    self.assertEqual(manifest['action']['default_icon'], manifest['icons'])
                    self.assertEqual(set(manifest['icons']), {'16', '32', '48', '128'})
                    if channel == 'firefox':
                        identity = manifest['browser_specific_settings']['gecko']['id']
                        self.assertEqual(manifest['background']['scripts'], ['background.mjs'])
                    else:
                        digest = hashlib.sha256(base64.b64decode(manifest['key'])).hexdigest()[:32]
                        identity = 'chrome-extension://' + ''.join(chr(97 + int(c, 16)) for c in digest) + '/'
                        self.assertEqual(manifest['background']['service_worker'], 'background.mjs')
                    self.assertEqual(package['identity'], identity)
                    identities.add(identity)
                    self.assertEqual(set(manifest['permissions']), {'bookmarks', 'storage', 'alarms', 'nativeMessaging'})
                    directory = root / channel
                    directory.mkdir()
                    for name, content in package['files'].items():
                        if name in manifest['icons'].values():
                            data = base64.b64decode(content, validate=True)
                            self.assertEqual(data, (ROOT / 'extensions/browser/icons' / name).read_bytes())
                            (directory / name).write_bytes(data)
                        else:
                            (directory / name).write_text(content, encoding='utf-8')
                    self.assertTrue(all((directory / icon).is_file() for icon in manifest['icons'].values()))
                    subprocess.run(['node', str(ROOT / 'apps/Windows/tests/browser_connection_check.mjs'),
                                    str(directory), channel], check=True, timeout=20)
            self.assertEqual(len(identities), 3)
