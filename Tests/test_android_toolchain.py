"""以临时 JDK 安装树验证工具链选择。测试不启动 Gradle，也不递增项目构建号。"""
import importlib
import os
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'scripts'))
android = importlib.import_module('build-android')


class AndroidToolchainTests(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.root = Path(folder.name)
        candidates = patch.object(android, '_jdk_candidates', side_effect=lambda: set(self.root.iterdir()))
        candidates.start()
        self.addCleanup(candidates.stop)

    def fixture(self, name, version, tools=('java', 'javac', 'jlink')):
        """仅创建查找所需的路径，避免依赖系统 JDK。"""
        home = self.root / name
        (home / 'bin').mkdir(parents=True)
        for tool in tools:
            (home / 'bin' / (tool + ('.exe' if os.name == 'nt' else ''))).touch()
        (home / 'release').write_text(f'JAVA_VERSION="{version}"\n', encoding='utf-8')
        return home

    def test_rejects_unsupported_or_broken_installations(self):
        self.fixture('old', '11.0.24')
        self.fixture('partial', '30', ('java', 'javac'))
        self.fixture('invalid', '99oops')
        damaged = self.fixture('broken', '32')
        (damaged / 'release').write_bytes(b'\xff')
        with self.assertRaisesRegex(SystemExit, 'JDK 17'):
            android.select_jdk()
        ready = self.fixture('ready', '17')
        self.assertEqual(android.select_jdk(), ready)

    def test_version_order_and_explicit_tie_break(self):
        """按数字比较版本，明确配置的同版 JDK 不应被安装路径的字母顺序覆盖。"""
        selected = self.fixture('a', '21.0.10+5')
        self.fixture('z', '21.0.10')
        self.fixture('other', '21.0.9')
        with patch.dict(os.environ, JAVA_HOME=str(selected)):
            self.assertEqual(android.select_jdk(), selected)
            newest = self.fixture('next', '22.0.1')
            self.assertEqual(android.select_jdk(), newest)
