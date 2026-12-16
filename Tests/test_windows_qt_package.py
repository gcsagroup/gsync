"""用临时文件验证 Qt 发布的回滚与清理，仅操作当前测试创建的目录。"""
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "scripts"))
from windows_qt import publish_qt


class WindowsQtPackage(unittest.TestCase):
    def test_locked_package(self):
        """目录句柄被占用时只能替换相同运行库下的两个程序，第二个失败须完整还原。"""
        for mode in ("same", "changed", "locked"):
            with self.subTest(mode=mode), tempfile.TemporaryDirectory() as tmp:
                app, staged = Path(tmp) / "app", Path(tmp) / "staged"
                for folder in (app, staged):
                    folder.mkdir()
                    for exe in ("Gsync.exe", "Gsync-Server.exe"):
                        (folder / exe).write_text(folder.name)
                    (folder / "Qt6Core.dll").write_text(folder.name if mode == "changed" else "same")
                replace = Path.replace

                def replace_entry(source, destination):
                    if mode == "locked" and destination == app / "Gsync-Server.exe":
                        raise PermissionError
                    return replace(source, destination)

                with patch.object(Path, "rename", side_effect=PermissionError), patch.object(Path, "replace", replace_entry):
                    if mode == "same":
                        publish_qt(staged, app)
                    else:
                        with self.assertRaises(PermissionError):
                            publish_qt(staged, app)
                for exe in ("Gsync.exe", "Gsync-Server.exe"):
                    self.assertEqual((app / exe).read_text(), "staged" if mode == "same" else "app")

    def test_reject_other_directory(self):
        """误传配置或数据目录时不允许将其作为可替换的发布包。"""
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            (root / "data").mkdir()
            with self.assertRaises(ValueError):
                publish_qt(root / "staged", root / "data")
            self.assertTrue((root / "data").is_dir())

    def test_repeated_publish(self):
        """连续更新只保留最新程序，即使上一轮的旧文件直到现在才释放。"""
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            for version in ("first", "second", "third"):
                staged = root / "staged"
                staged.mkdir()
                (staged / version).touch()
                if version == "third":
                    (root / ".app-rollback").mkdir()
                    (root / ".app-rollback" / "locked.dll").touch()
                publish_qt(staged, root / "app")
                self.assertEqual(list(root.iterdir()), [root / "app"])
                self.assertEqual(list((root / "app").iterdir()), [root / "app" / version])

    def test_publish_failure(self):
        """模拟替换时临时目录消失，以及上一次在移动旧目录后中断，两种情况都不能丢掉可用版本。"""
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            app = root / "app"
            app.mkdir()
            (app / "Gsync.exe").touch()
            for interrupted in (False, True):
                if interrupted:
                    app.rename(root / ".app-rollback")
                with self.assertRaises(FileNotFoundError):
                    publish_qt(root / "missing", app)
                self.assertTrue((app / "Gsync.exe").is_file())
                self.assertEqual(list(root.iterdir()), [app])
