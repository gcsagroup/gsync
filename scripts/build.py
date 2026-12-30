#!/usr/bin/env python3
"""固定构建路径与递增版本；不安装真机、不上传商店、不改系统签名设置。"""
import argparse, datetime, json, os, plistlib, shutil, subprocess
from collections import deque
from pathlib import Path
from apple_toolchain import select_xcode
ROOT=Path(__file__).resolve().parents[1]
BUILD=ROOT/'build'

def bump(reason):
    """在工作区独占锁内登记构建号；关闭文件时由宿主系统释放锁。"""
    BUILD.mkdir(exist_ok=True)
    with (BUILD/'.version.lock').open('a+b') as lock:
        if os.name == 'nt':
            import msvcrt
            lock.seek(0)
            msvcrt.locking(lock.fileno(), msvcrt.LK_LOCK, 1)
        else:
            import fcntl
            fcntl.flock(lock,fcntl.LOCK_EX)
        number=int((ROOT/'BUILD_NUMBER').read_text().strip())+1
        (ROOT/'BUILD_NUMBER').write_text(str(number)+'\n')
        version=(ROOT/'VERSION').read_text().strip()
        record={'time':datetime.datetime.now().astimezone().isoformat(),'version':version,'build':number,'action':reason}
        with (BUILD/'build-history.jsonl').open('a') as output:output.write(json.dumps(record,ensure_ascii=False)+'\n')
    return version,number

def _failure_excerpt(log):
    """流式提取最近的构建诊断。完整日志仍留在文件中，无诊断时显示末尾上下文。"""
    tail = deque(maxlen=15)
    issues = deque(maxlen=35)
    with log.open(encoding='utf-8', errors='replace') as lines:
        for line in lines:
            line = line.rstrip('\r\n')
            tail.append(line)
            if 'error:' in line or 'warning:' in line:
                issues.append(line)
    return '\n'.join(issues or tail)


def run(args,log):
    """在项目根目录执行构建命令，失败时保留原退出码和日志路径。"""
    with log.open('w') as output:
        result=subprocess.run(args,cwd=ROOT,stdout=output,stderr=subprocess.STDOUT)
    if result.returncode:
        print(f'构建未通过，日志：{log}')
        print(_failure_excerpt(log))
        raise SystemExit(result.returncode)

def verify_product(target, platform, version, number):
    """按主包、凭据扩展的顺序回读指定平台的身份和版本，供构建回执与候选验收共用。"""
    if platform not in ('mac', 'ios'):
        raise ValueError('未知 Apple 构建平台')
    app_id = 'com.gcsa.pbsync' + ('.ios' if platform == 'ios' else '')
    relative_info = 'Contents/Info.plist' if platform == 'mac' else 'Info.plist'
    plugins = target / ('Contents/PlugIns' if platform == 'mac' else 'PlugIns')
    extensions = list(plugins.glob('*.appex'))
    if len(extensions) != 1:
        raise ValueError('主 App／凭据扩展身份或数量不一致，期望恰好一个扩展。')
    records = []
    # 集合比较会放过主包与扩展互换标识的产物。回执必须绑定标识与各自所在的包。
    for bundle, expected_id in ((target, app_id), (extensions[0], app_id + '.credentials')):
        info = plistlib.loads((bundle / relative_info).read_bytes())
        if not isinstance(info, dict) or info.get('CFBundleIdentifier') != expected_id:
            raise ValueError(f'主 App／凭据扩展身份或数量不一致：{bundle.name} 应为 {expected_id}')
        actual = (info.get('CFBundleShortVersionString'), info.get('CFBundleVersion'))
        if actual != (version, str(number)):
            raise ValueError(f'产物版本不一致：{bundle.name}，期望 {version} ({number})，回读 {actual}')
        records.append({'path':str(bundle.relative_to(BUILD)), 'bundleID':info['CFBundleIdentifier'],
                        'version':actual[0], 'build':actual[1]})
    return records

def build(platform, team=None, configuration='Debug'):
    signed = platform in ('mac-signed', 'device')
    if signed and not (team and len(team) == 10 and team.isalnum()):
        raise SystemExit('开发签名需要 --team 指定团队。')
    action = platform
    sdk = 'iphoneos' if action == 'device' else 'iphonesimulator' if action == 'ios' else 'macosx'
    toolchain = select_xcode(sdk)
    version,number=bump(action)
    (BUILD / f'apple-toolchain-{number}.log').write_text(toolchain, encoding='utf-8')
    if signed: platform = 'mac' if action == 'mac-signed' else 'ios'
    if platform in ('mac', 'mac-signed'):
        if not (BUILD/'f14-pack-env/bin/python').is_file():
            raise SystemExit('缺少 Mac 打包环境，请先按 distribution/BUILD.md 安装构建依赖。')
        run([str(BUILD/'f14-pack-env/bin/python'), 'scripts/freeze-connector.py'],BUILD/f'connector-{number}.log')
    run(['xcodegen','generate','--spec',str(ROOT/'apps/Apple/project.yml')],BUILD/f'generate-{number}.log')
    if platform=='test-bundles':
        run(['/usr/bin/xcrun','--sdk','macosx','swift','build','--build-tests','--scratch-path',str(BUILD/'swift')],BUILD/f'test-bundles-{number}.log')
        return
    if platform=='core-tests':
        run(['/usr/bin/xcrun','--sdk','macosx','swift','test','--scratch-path',str(BUILD/'swift'),'--parallel'],BUILD/f'core-tests-{number}.log')
        print(f'核心测试通过：{BUILD/f"core-tests-{number}.log"}');return
    if platform=='cli':
        run(['/usr/bin/xcrun','--sdk','macosx','swift','build','--scratch-path',str(BUILD/'swift'),'--product','pbsync'],BUILD/f'cli-{number}.log')
        # macOS 可能仍缓存旧 inode 的代码签名；在同目录完成签名与校验后原子替换。
        staged = BUILD/f'.pbsync-{number}'
        try:
            shutil.copy2(BUILD/'swift/debug/pbsync', staged)
            run(['codesign','--force','--sign','-','--identifier','com.gcsa.pbsync.nativehost',str(staged)], BUILD/f'sign-cli-{number}.log')
            run(['codesign','--verify','--strict',str(staged)], BUILD/f'verify-cli-{number}.log')
            os.replace(staged, BUILD/'pbsync')
        finally:
            staged.unlink(missing_ok=True)
        print(f'CLI 构建 {number}：{BUILD/"pbsync"}');return
    scheme='PBsyncMac' if platform=='mac' else 'PBsyncIOS'
    destination='platform=macOS' if platform=='mac' else 'generic/platform=iOS Simulator'
    signing = ['CODE_SIGNING_ALLOWED=NO']
    if platform == 'ios' and not signed:
        signing = ['CODE_SIGNING_ALLOWED=YES', 'CODE_SIGN_IDENTITY=-']
    if signed:
        signing = ['-allowProvisioningUpdates',f'DEVELOPMENT_TEAM={team}','CODE_SIGN_IDENTITY=Apple Development']
        if platform == 'ios': destination = 'generic/platform=iOS'
    run(['/usr/bin/xcodebuild','-project',str(ROOT/'apps/Apple/PBsync.xcodeproj'),'-scheme',scheme,'-configuration',configuration,'-destination',destination,'-derivedDataPath',str(BUILD/'apple'),*signing,f'MARKETING_VERSION={version}',f'CURRENT_PROJECT_VERSION={number}','build'],BUILD/f'{platform}-{number}.log')
    if platform=='mac':
        source=BUILD/'apple/Build/Products'/configuration/'PB Sync.app';target=BUILD/'PB Sync.app'
        # 只更新本项目固定 App 目录；运行中版本由调用方先退出。
        if target.exists():shutil.rmtree(target)
        shutil.copytree(source,target)
        helper=target/'Contents/Resources/pbsync-connector'
        if not os.access(helper, os.X_OK) or not (helper.parent/'ConnectorNotices/Python-LICENSE.txt').is_file():
            raise ValueError('安装包缺少连接器或许可文本')
        if not signed:
            info=target/'Contents/Info.plist'
            data=plistlib.loads(info.read_bytes());data['PBsyncSharedContainer']=False
            info.write_bytes(plistlib.dumps(data))
            for extension in (target/'Contents/PlugIns').glob('*.appex'):
                run(['codesign','--force','--sign','-',str(extension)],BUILD/f'sign-extension-{number}.log')
            run(['codesign','--force','--sign','-',str(target)],BUILD/f'sign-app-{number}.log')
        run(['codesign','--verify','--deep','--strict',str(target)],BUILD/f'verify-signature-{number}.log')
    else:
        sdk='iphoneos' if signed else 'iphonesimulator'
        target=BUILD/'apple/Build/Products'/f'{configuration}-{sdk}'/'PB Sync.app'
    records=verify_product(target, platform, version, number)
    if signed:
        for product in records:
            bundle = BUILD/product['path']
            run(['codesign','--verify','--strict',str(bundle)],BUILD/f'verify-{bundle.stem}-{number}.log')
            ent = plistlib.loads(subprocess.check_output(['codesign','-d','--entitlements','-',str(bundle)],stderr=subprocess.DEVNULL))
            if ent.get('com.apple.developer.team-identifier') != team or 'group.com.gcsa.pbsync' not in ent.get('com.apple.security.application-groups',[]) or ent.get('com.apple.developer.authentication-services.autofill-credential-provider') is not True:
                raise ValueError(f'团队、共享容器或凭据权限回读失败：{bundle.name}')
    receipt={'time' :datetime.datetime.now().astimezone().isoformat(),'platform':platform,
             'signature':'development-verified' if signed else 'ad-hoc-verified' if platform=='mac' else 'simulator-no-distribution-signing',
             'products':records}
    (BUILD/f'product-{action}-{number}.json').write_text(json.dumps(receipt,ensure_ascii=False,indent=2)+'\n')
    print(f'Ver {version} ({number})：{target}；主 App 与凭据扩展版本回读一致。')
    if platform=='mac' and not signed:print('本机临时签名验证通过；系统提供器及正式分发仍待受信任签名验收。')

if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('target',choices=['mac','ios','cli','core-tests','test-bundles','mac-signed','device'])
    parser.add_argument('--team')
    parser.add_argument('--configuration',choices=['Debug','Release'],default='Debug',help='Apple App 的 Xcode 构建配置')
    args=parser.parse_args()
    build(args.target,args.team,args.configuration)
