"""通过临时构建目录验证离线打包失败恢复，不运行实际的冻结工具。"""
import importlib.util
from pathlib import Path
import subprocess
import tempfile
import unittest
from unittest.mock import Mock, patch

spec = importlib.util.spec_from_file_location('freeze', Path(__file__).resolve().parents[1] / 'scripts/freeze-connector.py')
freeze = importlib.util.module_from_spec(spec)
spec.loader.exec_module(freeze)


class FreezeTests(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)
        folder = self.root / 'tools/connectors'
        folder.mkdir(parents=True)
        (folder / 'requirements-lock.txt').write_text('demo==1\n')
        (folder / 'requirements-build.txt').write_text('-r requirements-lock.txt\ndemo==1\n')
        self.out = self.root / 'build/mac-connector'
        self.notices = self.out / 'ConnectorNotices'
        self.notices.mkdir(parents=True)
        (self.notices / 'old').write_text('old')
        self.binary = self.out / 'pbsync-connector'
        self.binary.write_bytes(b'old')
        license_file = self.root / 'LICENSE.txt'
        license_file.write_text('new')
        self.dist = Mock(version='1', files=[Path('demo.dist-info/licenses/NOTICE')])
        self.dist.locate_file.return_value = license_file
        self.lookup = self.enterContext(patch.object(freeze.metadata, 'distribution', return_value=self.dist))
        self.enterContext(patch.object(freeze.sysconfig, 'get_path', return_value=str(self.root)))
        self.run = self.enterContext(patch.object(freeze.subprocess, 'run'))

    def assert_previous(self):
        self.assertEqual(self.binary.read_bytes(), b'old')
        self.assertEqual((self.notices / 'old').read_text(), 'old')

    def test_failures_keep_previous_pair(self):
        self.dist.version = '2'
        with self.assertRaises(SystemExit):
            freeze.freeze(self.root)
        self.dist.locate_file.assert_not_called()
        self.run.assert_not_called()
        self.dist.version = '1'
        self.run.side_effect = subprocess.CalledProcessError(1, 'PyInstaller')
        with self.assertRaises(subprocess.CalledProcessError):
            freeze.freeze(self.root)
        self.run.side_effect = None
        with self.assertRaises(SystemExit):
            freeze.freeze(self.root)
        self.assert_previous()

    def test_replace_failure_rolls_back_then_retry_publishes_pair(self):
        def build(command, check):
            stage = command[command.index('--distpath') + 1]
            (stage / self.binary.name).write_bytes(b'new')
        self.run.side_effect = build
        with patch.object(Path, 'replace', side_effect=PermissionError), self.assertRaises(PermissionError):
            freeze.freeze(self.root)
        self.assert_previous()
        self.lookup.reset_mock()
        freeze.freeze(self.root)
        self.lookup.assert_called_once_with('demo')
        self.assertEqual(self.binary.read_bytes(), b'new')
        self.assertEqual((self.notices / 'demo/licenses/NOTICE').read_text(), 'new')
        self.assertFalse((self.notices / 'old').exists())

    def test_escape_is_rejected_before_build(self):
        self.dist.files = [Path('demo.dist-info/../../LICENSE.txt')]
        with self.assertRaises(ValueError):
            freeze.freeze(self.root)
        self.run.assert_not_called()
        self.assert_previous()
