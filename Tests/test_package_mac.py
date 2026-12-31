"""在临时目录模拟复制、验签与制盘，仅使用合成包，不签名或挂载真实镜像。"""
import importlib.util
from pathlib import Path
import plistlib
import shutil
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

SCRIPTS = Path(__file__).resolve().parents[1] / 'scripts'
sys.path.insert(0, str(SCRIPTS))
spec = importlib.util.spec_from_file_location('package_mac', SCRIPTS / 'package-mac.py')
mac = importlib.util.module_from_spec(spec)
spec.loader.exec_module(mac)


class PackageMacTests(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        self.app = self.root / 'PB Sync.app'
        self.plugin = self.app / 'Contents/PlugIns/Credentials.appex'
        self.bundle(self.app, 'com.gcsa.pbsync')
        self.bundle(self.plugin, 'com.gcsa.pbsync.credentials')
        self.connector = self.app / 'Contents/Resources/pbsync-connector'
        self.connector.parent.mkdir()
        self.connector.write_bytes(b'fixture')
        self.connector.chmod(0o755)
        self.output = self.root / 'distribution/PB Sync-Mac-5.5-42.dmg'
        self.output.parent.mkdir()
        self.output.write_bytes(b'old')
        self.enterContext(patch.object(mac.build, 'BUILD', self.root))
        self.run = self.enterContext(patch.object(mac.subprocess, 'run', side_effect=self.command))

    def bundle(self, folder, identity, version='5.5'):
        path = folder / 'Contents/Info.plist'
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(plistlib.dumps(dict(CFBundleIdentifier=identity,
                                            CFBundleShortVersionString=version, CFBundleVersion='42')))

    def command(self, args, check):
        if args[0] == 'ditto':
            shutil.copytree(args[1], args[2])
        elif args[0] == 'codesign':
            self.assertNotEqual(args[-1], self.app)
            self.checked = args[-1]
        elif args[1] == 'create':
            self.assertEqual(self.checked.parent, args[args.index('-srcfolder') + 1])
            args[-1].write_bytes(b'new')

    def test_verifies_staged_copy_before_replacing(self):
        self.assertEqual(mac.package(), self.output)
        self.assertEqual(self.output.read_bytes(), b'new')
        self.assertFalse(self.checked.exists())

    def test_invalid_metadata_or_connector_stops_before_sign_check(self):
        self.bundle(self.plugin, 'com.gcsa.pbsync.credentials', '5.6')
        with self.assertRaises(ValueError):
            mac.package()
        self.bundle(self.app, 'com.gcsa.pbsync', '../bad')
        with self.assertRaises(ValueError):
            mac.package()
        self.connector.write_bytes(b'')
        with self.assertRaises(SystemExit):
            mac.package()
        self.assertEqual(self.run.call_count, 3)
        self.assertEqual(self.output.read_bytes(), b'old')

    def test_verification_failure_preserves_previous_image(self):
        def fail_verify(args, check):
            if args[:2] == ['hdiutil', 'verify']:
                raise subprocess.CalledProcessError(1, args)
            self.command(args, check)
        self.run.side_effect = fail_verify
        with self.assertRaises(subprocess.CalledProcessError):
            mac.package()
        self.assertEqual(list(self.output.parent.iterdir()), [self.output])
        self.assertEqual(self.output.read_bytes(), b'old')
