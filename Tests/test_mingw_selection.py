"""使用临时工具文件和模拟探测响应验证本机 MinGW 选择，不启动构建或递增版本号。"""
import importlib.util
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

SCRIPTS = Path(__file__).resolve().parents[1] / 'scripts'
sys.path.insert(0, str(SCRIPTS))
spec = importlib.util.spec_from_file_location('native_build', SCRIPTS / 'build-windows.py')
native = importlib.util.module_from_spec(spec)
spec.loader.exec_module(native)
PREFIX = 'x86_64-w64-mingw32-'


class MinGWSelection(unittest.TestCase):
    def setUp(self):
        root = tempfile.TemporaryDirectory()
        self.addCleanup(root.cleanup)
        self.root = Path(root.name)

    def installation(self, name):
        folder = self.root / name
        folder.mkdir()
        for tool in (PREFIX + 'gcc', PREFIX + 'g++', 'windres', 'objdump'):
            (folder / (tool + '.exe')).touch()
        return folder

    def test_skips_timeout_and_wrong_architecture_without_mixing_tools(self):
        paths = [self.installation(v) for v in ('9.4', '10.2', '11.0', '12.0')]
        calls = []

        def probe(args, **options):
            compiler, option = Path(args[0]), args[1]
            name = compiler.parent.name
            calls.append((name, option))
            if name == '12.0':
                raise subprocess.TimeoutExpired(args, options['timeout'])
            if option == '-dumpmachine':
                if name == '11.0' and compiler.name.endswith('g++.exe'):
                    return 'i686-w64-mingw32'
                return PREFIX[:-1]
            return name

        with patch.object(native.subprocess, 'check_output', side_effect=probe):
            selected, version, rc, dump = native._native_mingw(PREFIX, paths + paths)
        self.assertEqual((selected, version), (paths[1], '10.2'))
        self.assertEqual((Path(rc).parent, Path(dump).parent), (selected, selected))
        self.assertNotIn(('9.4', '-dumpmachine'), calls)
        self.assertEqual(calls.count(('12.0', '-dumpfullversion')), 1)

    def test_incomplete_or_broken_tools_cannot_win(self):
        folder = self.installation('broken')
        (folder / 'windres.exe').unlink()
        with patch.object(native.subprocess, 'check_output', side_effect=OSError) as probe:
            with self.assertRaises(SystemExit):
                native._native_mingw(PREFIX, [folder])
            probe.assert_not_called()
            (folder / (PREFIX + 'windres.exe')).touch()
            with self.assertRaises(SystemExit):
                native._native_mingw(PREFIX, [folder])
            probe.assert_called_once()
