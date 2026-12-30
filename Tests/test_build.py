"""F03：验证最终产物身份和版本，不以命令参数代替回读。"""
import importlib.util,os,plistlib,sys,tempfile,unittest
from pathlib import Path
ROOT=Path(__file__).resolve().parents[1]
# 与直接运行构建入口一样解析同目录中的工具链选择模块。
sys.path.insert(0,str(ROOT/'scripts'))
spec=importlib.util.spec_from_file_location('build_script',ROOT/'scripts/build.py');m=importlib.util.module_from_spec(spec);spec.loader.exec_module(m)
class BuildReceiptTests(unittest.TestCase):
    def setUp(self):
        self.tmp=tempfile.TemporaryDirectory(prefix='pbsync-build-test-');self.root=Path(self.tmp.name)
        self.old=m.BUILD;m.BUILD=self.root
    def tearDown(self):m.BUILD=self.old;self.tmp.cleanup()
    def fixture(self,platform='mac',extension_build='7',extension_id=None,main_id=None):
        target=self.root/'PBsync.app';suffix='Contents/Info.plist' if platform=='mac' else 'Info.plist'
        plugin=target/('Contents/PlugIns' if platform=='mac' else 'PlugIns')/'Credentials.appex'
        app_id='com.gcsa.pbsync'+('.ios' if platform=='ios' else '')
        for bundle,identifier,number in [(target,main_id or app_id,'7'),(plugin,extension_id or app_id+'.credentials',extension_build)]:
            path=bundle/suffix;path.parent.mkdir(parents=True,exist_ok=True)
            path.write_bytes(plistlib.dumps({'CFBundleIdentifier':identifier,'CFBundleShortVersionString':'1.0','CFBundleVersion':number}))
        return target
    def test_mac_and_ios_receipts(self):
        for platform in ['mac','ios']:
            with self.subTest(platform=platform):self.assertEqual(len(m.verify_product(self.fixture(platform),platform,'1.0',7)),2)
    def test_rejects_stale_extension_version(self):
        with self.assertRaisesRegex(ValueError,'版本不一致'):m.verify_product(self.fixture(extension_build='1'),'mac','1.0',7)
    def test_rejects_wrong_bundle_identity(self):
        with self.assertRaisesRegex(ValueError,'身份或数量'):m.verify_product(self.fixture(extension_id='wrong.id'),'mac','1.0',7)

    def test_rejects_swapped_bundle_roles(self):
        """即使两个标识和构建号均齐全，也不能将主 App 与凭据扩展互换。"""
        for platform, app_id in [('mac', 'com.gcsa.pbsync'), ('ios', 'com.gcsa.pbsync.ios')]:
            with self.subTest(platform=platform):
                target = self.fixture(platform, main_id=app_id + '.credentials', extension_id=app_id)
                with self.assertRaisesRegex(ValueError, '身份或数量'):
                    m.verify_product(target, platform, '1.0', 7)

    def test_rejects_extra_extension_and_unknown_platform(self):
        """遇到未知平台或额外扩展时，不发出可用于验收的构建回执。"""
        target = self.fixture()
        with self.assertRaisesRegex(ValueError, '平台'):
            m.verify_product(target, 'unknown', '1.0', 7)
        (target / 'Contents/PlugIns/Extra.appex').mkdir()
        with self.assertRaisesRegex(ValueError, '身份或数量'):
            m.verify_product(target, 'mac', '1.0', 7)

    def test_failed_build_log_excerpt(self):
        """超长日志只展示最后 35 条诊断，没有诊断时退回最后 15 行。"""
        log = self.root / 'build.log'
        noise = [f'phase {i}' for i in range(100)]
        issues = [f'warning: 警告 {i}' for i in range(40)] + ['error: 最后一个错误']
        log.write_text('\n'.join(issues + noise), encoding='utf-8')
        self.assertEqual(m._failure_excerpt(log).splitlines(), issues[-35:])
        log.write_text('\n'.join(noise), encoding='utf-8')
        self.assertEqual(m._failure_excerpt(log).splitlines(), noise[-15:])

    def test_rejects_missing_extension(self):
        target=self.fixture();import shutil;shutil.rmtree(target/'Contents/PlugIns')
        with self.assertRaisesRegex(ValueError,'身份或数量'):m.verify_product(target,'mac','1.0',7)
    def test_generator_keeps_all_four_version_variables(self):
        text=(ROOT/'apps/Apple/project.yml').read_text(encoding='utf-8')
        self.assertEqual(text.count('CFBundleVersion: $(CURRENT_PROJECT_VERSION)'),4)
        self.assertEqual(text.count('CFBundleShortVersionString: $(MARKETING_VERSION)'),4)
    def test_ios_webdav_network_scope(self):
        """工程重新生成时仍仅对私网 IPv4 放开 HTTP，保留系统的局域网权限说明。"""
        spec = (ROOT / 'apps/Apple/project.yml').read_text(encoding='utf-8')
        info = plistlib.loads((ROOT / 'apps/Apple/Resources/iOS-Info.plist').read_bytes())
        policy = info['NSAppTransportSecurity']
        self.assertFalse(policy.get('NSAllowsArbitraryLoads'))
        ranges = ['10.0.0.0/8', '172.16.0.0/12', '192.168.0.0/16']
        self.assertEqual(policy['NSExceptionDomains'], {
            cidr: {'NSExceptionAllowsInsecureHTTPLoads': True} for cidr in ranges
        })
        for cidr in ranges:
            self.assertIn(f'"{cidr}":\n              NSExceptionAllowsInsecureHTTPLoads: true', spec)
        self.assertIn('NSLocalNetworkUsageDescription: ' + info['NSLocalNetworkUsageDescription'], spec)

    def test_apple_display_names(self):
        """工程重新生成后，启动器和系统凭据提供器应保留相同的品牌写法。"""
        spec=(ROOT/'apps/Apple/project.yml').read_text(encoding='utf-8').splitlines()
        # 手机系统设置里用“自动填充”说明用途，桌面扩展保留现有名称。
        for display, names in (('PB Sync', ['Mac','iOS']), ('PB Sync 凭据', ['ProviderMac']),
                               ('PB Sync 自动填充', ['ProviderIOS'])):
            self.assertEqual(sum(line.strip()=='CFBundleDisplayName: '+display for line in spec),len(names))
            for name in names:
                info=plistlib.loads((ROOT/'apps/Apple/Resources'/f'{name}-Info.plist').read_bytes())
                self.assertEqual(info['CFBundleDisplayName'],display)
                self.assertEqual(info['CFBundleName'],display if name.startswith('Provider') else '$(PRODUCT_NAME)')


class WindowsPublishTests(unittest.TestCase):
    """Windows 构建始终使用固定入口，替换失败也不能产生易混淆的版本副本。"""

    def test_branded_executable_resources(self):
        # 改名后 EXE 元数据必须跟随发布入口，浏览器扩展资源仍由客户端携带。
        windows = importlib.import_module('build-windows')
        with tempfile.TemporaryDirectory() as tmp:
            for filename, description in [('Gsync.exe', 'Gsync Windows'), ('Gsync-Server.exe', 'Gsync 同步服务')]:
                with self.subTest(filename=filename):
                    resource = windows.write_resource(filename, description, '5.5', 1, Path(tmp))
                    text = resource.read_text(encoding='utf-8')
                    self.assertEqual(resource.stem, Path(filename).stem)
                    self.assertIn(f'VALUE "FileDescription", "{description}"', text)
                    self.assertIn(f'VALUE "OriginalFilename", "{filename}"', text)
                    self.assertEqual('310 RCDATA' in text, filename == 'Gsync.exe')

    @unittest.skipUnless(os.name == 'nt', '需要 Windows 文件占用语义')
    def test_retry_after_closing_in_use_executable(self):
        windows = importlib.import_module('build-windows')
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            current = root / 'Gsync.exe'
            current.write_bytes(b'old')
            with tempfile.TemporaryDirectory(dir=root) as staging:
                candidate = Path(staging) / current.name
                candidate.write_bytes(b'new')
                # 普通 Windows 文件句柄拒绝删除共享，模拟运行中 EXE 无法被替换。
                with current.open('rb') as locked:
                    with self.assertRaisesRegex(SystemExit, '无法更新'):
                        windows.publish(candidate, current)
                    self.assertEqual(locked.read(), b'old')
                    self.assertEqual(list(root.glob('*.exe')), [current])
                windows.publish(candidate, current)
            self.assertEqual(list(root.iterdir()), [current])
            self.assertEqual(current.read_bytes(), b'new')


if __name__=='__main__':unittest.main()
