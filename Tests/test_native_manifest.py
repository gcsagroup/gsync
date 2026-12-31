"""仅在临时目录验证浏览器通信入口的发布顺序和调用方隔离。"""
import json
import runpy
import shlex
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

install = runpy.run_path(str(Path(__file__).resolve().parents[1] / 'scripts/install-native-host.py'))['install']


class NativeManifestTests(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.profile = Path(tmp.name) / "测试 ' profile"
        self.directory = Path(tmp.name) / 'manifests'
        self.allow = self.profile / 'allowed-native-callers.json'

    def test_browser_arguments_and_retry(self):
        # 两种浏览器重用同一授权列表，重复安装不增加重复身份，带引号的路径仍是一个参数。
        origin = 'chrome-extension://' + 'a' * 32 + '/'
        for _ in range(2):
            path = install(self.profile, 'chrome', origin, self.profile, self.directory)
        self.assertEqual(json.loads(path.read_text('utf-8'))['allowed_origins'], [origin])
        command = shlex.split((self.profile / 'native-host-chrome.sh').read_text('utf-8').splitlines()[1])
        self.assertEqual(command[-4:], ['--bookmark-profile', str(self.profile.resolve()), '--caller', '${1:-}'])
        install(self.profile, 'firefox', 'demo@test', self.profile, self.directory / 'firefox')
        script = (self.profile / 'native-host-firefox.sh').read_text('utf-8')
        self.assertNotIn('--bookmark-profile', script)
        self.assertIn('${2:-}', script)
        self.assertEqual(json.loads(self.allow.read_text()), [origin, 'demo@test'])

    def test_preparation_failure_preserves_files(self):
        # 最后一项权限设置失败时，旧授权和启动器仍应完整且无暂存文件。
        self.profile.mkdir()
        self.allow.write_text('["old"]')
        with patch('os.chmod', side_effect=[None, None, OSError('failed')]), self.assertRaises(OSError):
            install(self.profile, 'firefox', 'new@test', None, self.directory)
        self.assertEqual(list(self.profile.iterdir()), [self.allow])
        self.assertEqual(self.allow.read_text(), '["old"]')
        self.assertFalse(list(self.directory.iterdir()))

    def test_malformed_allowlist_is_never_published(self):
        self.profile.mkdir()
        for invalid in ['"demo@test"', '[123]']:
            self.allow.write_text(invalid)
            with self.assertRaises(SystemExit):
                install(self.profile, 'firefox', 'demo@test', None, self.directory)
            self.assertEqual(self.allow.read_text(), invalid)
            self.assertFalse(self.directory.exists())
