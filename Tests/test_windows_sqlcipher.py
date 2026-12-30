"""隔离 Windows 构建目录和编译器，验证输入校验、增量替换和编译失败时的旧对象保留。"""
import os
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'scripts'))
import windows_sqlcipher as sql


class SQLCipherBuildTests(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)
        self.target = self.root / 'build'
        self.include = self.target / 'deps/sqlcipher'
        self.output = self.target / 'sqlcipher.o'
        library = self.root / 'lib/libcrypto.a'
        library.parent.mkdir()
        library.write_bytes(b'fixture')
        env = patch.dict(os.environ, PBSYNC_MINGW_OPENSSL=str(self.root))
        env.start()
        self.addCleanup(env.stop)

    def build(self):
        """测试入口只交给替身编译器，实际开发环境的输出目录不参与测试。"""
        return sql.build_sqlcipher(self.target, str(self.root / 'gcc'), self.root / 'log')

    @patch.object(sql, 'run')
    def test_unchanged_files_keep_timestamps_and_changed_tail_is_repaired(self, run):
        """编译照常执行，只有真实内容差异触发替换，不能凭长度和时间戳复用损坏文件。"""
        run.side_effect = lambda args, log: Path(args[-1]).write_bytes(b'compiled-object')
        include, libs = self.build()
        self.assertEqual((include, Path(libs[0])), (self.include, self.output))
        files = [*include.iterdir(), self.output]
        for path in files:
            os.utime(path, (1000000000, 1000000000))
        before = [path.stat().st_mtime_ns for path in files]
        self.build()
        self.assertEqual(run.call_count, 2)
        self.assertEqual([path.stat().st_mtime_ns for path in files], before)
        source = include / 'sqlite3.c'
        with source.open('r+b') as file:
            file.seek(-1, os.SEEK_END)
            file.write(b'\0')
        self.build()
        self.assertEqual(source.read_bytes(), (ROOT / 'Sources/SQLCipher/sqlite3.c').read_bytes())

    @patch.object(sql, 'run')
    def test_failed_or_empty_compile_keeps_previous_object(self, run):
        """编译失败或空输出不得覆盖上一轮可链接的目标，也不能留下半成品。"""
        self.target.mkdir()
        self.output.write_bytes(b'old')

        def fail(args, log):
            Path(args[-1]).write_bytes(b'truncated')
            raise SystemExit(1)

        run.side_effect = fail
        with self.assertRaises(SystemExit):
            self.build()
        run.side_effect = lambda args, log: Path(args[-1]).touch()
        with self.assertRaisesRegex(ValueError, '未生成'):
            self.build()
        self.assertEqual(self.output.read_bytes(), b'old')
        self.assertFalse(list(self.target.glob('sqlcipher-*')))

    def test_bad_vendor_snapshot_leaves_inputs_intact(self):
        """快照不匹配时，连先读取的新 SQL 模板也不能提前发布。"""
        self.include.mkdir(parents=True)
        header = self.include / 'sql_vault_schema.hpp'
        header.write_bytes(b'old-schema')
        for module in ['VaultFormat', 'SQLCipher']:
            (self.root / 'Sources' / module).mkdir(parents=True)
        (self.root / 'Sources/VaultFormat/schema.sql').write_bytes(b'new-schema')
        (self.root / 'Sources/SQLCipher/sqlite3.c').write_bytes(b'wrong-version')
        with patch.object(sql, 'ROOT', self.root), patch.object(sql, 'run') as run:
            with self.assertRaisesRegex(ValueError, '校验失败'):
                self.build()
            run.assert_not_called()
        self.assertEqual(header.read_bytes(), b'old-schema')
