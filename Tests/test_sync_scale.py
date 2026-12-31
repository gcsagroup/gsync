"""只用临时文件和固定回执验证规模脚本，运行时无需 Apple CLI。"""
import runpy
import tempfile
import unittest
from pathlib import Path

scale = runpy.run_path(str(Path(__file__).resolve().parents[1] / 'scripts/stress-sync.py'))


class ScaleTests(unittest.TestCase):
    # 即使以 -O 启动，也要真正执行两个设备的读写和离线更新检查。
    def test_full_sequence(self):
        calls = []

        def run(stage, command, *args):
            calls.append(command)
            if command == 'export':
                target = args[args.index('--output') + 1]
                with target.open('w', encoding='utf-8') as stream:
                    stream.write('username,password\n')
                    for i in range(5000):
                        stream.write(f'user{i},SYNTHETIC-{int(i < 1000)}\n')
            count = 10000 if stage.startswith('bookmarks') else 5000
            return dict(created=True, changed=1000 if stage == '离线修改' else count, items=count,
                        uploaded=1000, downloaded=1000, pending=0, revisions=6000, deleted=0, exported=True)

        with tempfile.TemporaryDirectory() as tmp:
            scale['exercise'](Path(tmp), run)
        self.assertEqual(calls, ['create', 'import', 'sync', 'connect'] * 2 +
                         ['import', 'sync', 'sync', 'sync', 'inspect', 'export'])

    # 不接受布尔与整数混用，也不把重复的正确行折叠为成功。
    def test_bad_receipts_and_exports(self):
        with tempfile.TemporaryDirectory() as tmp:
            with self.assertRaisesRegex(ValueError, 'created'):
                scale['exercise'](Path(tmp), lambda *args: {'created': 1})
            path = Path(tmp) / 'export.csv'
            for rows in ['', 'user0,SYNTHETIC-1\n' * 2, 'user0,SYNTHETIC-0\n']:
                path.write_text('username,password\n' + rows, encoding='utf-8')
                with self.assertRaises(ValueError):
                    scale['verify_export'](path, 1, 1)
