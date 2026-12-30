"""在仓库清单、临时目录和内存 ZIP 上验证构建输入，不访问实际发布目录或依赖缓存。"""
import io
import sys
import tempfile
import unittest
import zipfile
from pathlib import Path
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'scripts'))
import source_kit_inputs as kit


class SourceKitTests(unittest.TestCase):
    def test_required_resources_and_test_helpers(self):
        """从源码包恢复后，XcodeGen 和统一测试引用的跨目录资源必须仍在。"""
        paths = kit.source_files(ROOT)
        names = {path.relative_to(ROOT).as_posix() for path in paths}
        self.assertEqual(len(names), len(paths))
        self.assertTrue({'assets/branding/gsync.png', 'assets/mobile/PBsyncActions.ttf',
                         'apps/Windows/tests/browser_connection_check.mjs',
                         'apps/Windows/tests/browser_credentials_check.mjs',
                         'apps/Windows/qt/qml/BookmarkFilters.js',
                         'apps/Windows/qt/qml/BookmarkTree.js'} <= names)
        catalog = ROOT / 'apps/Apple/Resources/VaultLanding.xcassets'
        for path in catalog.rglob('*'):
            if path.suffix in {'.json', '.svg'}:
                self.assertIn(path.relative_to(ROOT).as_posix(), names)
        self.assertFalse(any(name.startswith('build/') for name in names))

    @patch.object(kit, 'PATTERNS', {'inputs': ('required.txt',)})
    def test_missing_input_and_redirected_directory(self):
        """缺失文件或父目录被重定向时拒绝读取，即使目标还在同一临时目录。"""
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            with self.assertRaisesRegex(ValueError, '缺少'):
                kit.source_files(root)
            actual = root / 'actual'
            actual.mkdir()
            (actual / 'required.txt').write_bytes(b'other')
            try:
                (root / 'inputs').symlink_to(actual, target_is_directory=True)
            except OSError as error:
                self.skipTest(f'当前文件系统无法创建目录链接：{error}')
            with self.assertRaisesRegex(ValueError, '无法归档'):
                kit.source_files(root)

    def test_archive_entry_identity_and_content(self):
        """同名成员不能被集合去重掩盖，文件内容也必须与构建输入一致。"""
        with zipfile.ZipFile(io.BytesIO(), 'w', zipfile.ZIP_DEFLATED) as archive:
            archive.writestr('input', b'value')
            kit.verify_archive(archive, {'input': b'value'})
            with self.assertRaisesRegex(ValueError, '回读'):
                kit.verify_archive(archive, {'input': b'other'})
            with self.assertRaisesRegex(ValueError, '条目'):
                kit.verify_archive(archive, {'other': b'value'})
            with self.assertWarns(UserWarning):
                archive.writestr('input', b'value')
            with self.assertRaisesRegex(ValueError, '重复'):
                kit.verify_archive(archive, {'input': b'value'})
