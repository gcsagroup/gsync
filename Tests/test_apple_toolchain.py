"""用模拟的 Xcode 版本和 SDK 探测回执测试选择逻辑，不运行系统命令或切换系统开发目录。"""
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'scripts'))
import apple_toolchain as apple


class AppleToolchainTests(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)
        self.versions = {}
        self.sdks = {}
        self.probes = []
        for hook in (patch.dict(os.environ, DEVELOPER_DIR=''),
                     patch.object(apple, '_installations', side_effect=lambda: set(self.versions)),
                     patch.object(apple.subprocess, 'run', side_effect=self.probe)):
            hook.start()
            self.addCleanup(hook.stop)

    def install(self, name, version, sdk):
        """只创建查找所需的路径，探测结果由测试指定。"""
        path = self.root / (name + '.app') / 'Contents/Developer'
        tool = path / 'usr/bin/xcodebuild'
        tool.parent.mkdir(parents=True)
        tool.touch()
        self.versions[path] = version
        self.sdks[path] = sdk
        return path

    def probe(self, command, env, **options):
        """区分系统默认、候选版本和目标 SDK，记录实际探测的目录顺序。"""
        if command[0].endswith('xcode-select'):
            return subprocess.CompletedProcess(command, 0, '')
        path = Path(env['DEVELOPER_DIR'])
        if command[0].endswith('xcodebuild'):
            if self.versions[path] is None:
                raise subprocess.TimeoutExpired(command, options['timeout'])
            return subprocess.CompletedProcess(command, 0, self.versions[path])
        self.probes.append(path)
        return subprocess.CompletedProcess(command, 0, self.sdks[path])

    def test_skips_broken_installations_and_stops_at_first_usable_sdk(self):
        self.install('old', 'Xcode 26.9', '26.1')
        best = self.install('ready', 'Xcode 26.10\nBuild version 1', '26.2')
        missing = self.install('new', 'Xcode 27', '')
        self.install('malformed', 'Xcode 99bad', '99')
        self.install('hung', None, '99')
        report = apple.select_xcode('iphoneos')
        self.assertEqual(self.probes, [missing, best])
        self.assertEqual(os.environ['DEVELOPER_DIR'], str(best))
        self.assertIn('iphoneos 26.2', report)

    def test_configured_tie_and_failure_preserve_environment(self):
        """可用版本相同时保留用户偏好，所有 SDK 探测失败时不改变环境。"""
        self.install('first', 'Xcode 27', '27')
        chosen = self.install('second', 'Xcode 27', '27')
        os.environ['DEVELOPER_DIR'] = str(chosen.parents[1])
        apple.select_xcode('macosx')
        self.assertEqual(self.probes, [chosen])
        self.sdks = dict.fromkeys(self.sdks, 'unknown')
        with self.assertRaises(SystemExit):
            apple.select_xcode('macosx')
        self.assertEqual(os.environ['DEVELOPER_DIR'], str(chosen))
