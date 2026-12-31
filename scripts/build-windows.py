#!/usr/bin/env python3
"""构建 Windows Qt 客户端和 WebDAV 服务，可显式选择旧 Win32 构建。"""
from __future__ import annotations

import argparse
import os
from pathlib import Path
import re
import shutil
import subprocess
import tempfile

from build import ROOT, BUILD, bump, run
from windows_browser_resources import write_browser_resources
from windows_sqlcipher import build_sqlcipher

TARGET = BUILD / 'windows'
SOURCE = ROOT / 'apps' / 'Windows'
UNIFIED = ROOT / 'Sources' / 'UnifiedVault'

def _probe(compiler: Path, option: str) -> str:
    """损坏或无法启动的编译器只淘汰当前安装，不阻塞其余候选。"""
    try:
        return subprocess.check_output([str(compiler), option], text=True, stderr=subprocess.DEVNULL,
                                       timeout=15).strip()
    except (OSError, subprocess.SubprocessError, UnicodeError):
        return ''


def _native_mingw(prefix, candidates):
    """先按数字版本排序，再从高到低核对目标架构。同版本沿用 PATH 顺序。"""
    available = []
    for directory in dict.fromkeys(path.absolute() for path in candidates):
        cc = directory / (prefix + 'gcc.exe')
        cxx = directory / (prefix + 'g++.exe')
        if not cc.is_file() or not cxx.is_file():
            continue
        # Qt 自带的 windres 和 objdump 可能没有前缀，不能误取其他安装中的同名工具。
        tools = []
        for name in ('windres.exe', 'objdump.exe'):
            tool = directory / (prefix + name)
            tools.append(tool if tool.is_file() else directory / name)
        if not all(tool.is_file() for tool in tools):
            continue
        version = _probe(cxx, '-dumpfullversion')
        if re.fullmatch(r'[0-9]+(?:\.[0-9]+)*', version):
            available.append((tuple(map(int, version.split('.'))), cc, cxx, tools))
    for _, cc, cxx, tools in sorted(available, key=lambda entry: entry[0], reverse=True):
        if any(_probe(compiler, '-dumpmachine') != prefix.rstrip('-') for compiler in (cc, cxx)):
            continue
        version = _probe(cxx, '--version')
        if version:
            return cxx.parent, version.splitlines()[0], str(tools[0]), str(tools[1])
    raise SystemExit('未找到完整的本机 MinGW-w64 x64 工具链')


def select_mingw(prefix: str) -> tuple[str, str, str]:
    """为旧版 Win32 构建选择编译器及配套工具，只调整本次构建进程的 PATH。"""
    if os.name != 'nt':
        tools = [shutil.which(prefix + tool) for tool in ('gcc', 'g++', 'windres', 'objdump')]
        if not all(tools):
            raise SystemExit('缺少 Windows x64 MinGW-w64 编译器或二进制工具')
        return subprocess.check_output([tools[1], '--version'], text=True).splitlines()[0], tools[2], tools[3]
    candidates = [Path(p) for p in os.get_exec_path() if p]
    candidates.extend(Path('C:/Qt/Tools').glob('mingw*_64/bin'))
    candidates.extend(Path('C:/msys64') / name / 'bin' for name in ('ucrt64', 'mingw64'))
    directory, version, windres, objdump = _native_mingw(prefix, candidates)
    os.environ['PATH'] = str(directory) + os.pathsep + os.environ.get('PATH', '')
    return version, windres, objdump


def rc_path(path: Path) -> str:
    return '"' + path.as_posix().replace('"', '\\"') + '"'


def write_resource(exe_name: str, description: str, version: str, number: int, target: Path = TARGET) -> Path:
    """同一模板生成两个原生程序的图标、DPI 清单、许可与各自的版本信息。"""
    major, minor = map(int, version.split('.'))
    resource = target / (Path(exe_name).stem + '.rc')
    # 实心导航图标仅嵌入客户端，任务栏和文件图标仍使用资源 101。
    navigation = ''
    if exe_name == 'Gsync.exe':
        navigation = '\n'.join(f'{resource_id} ICON {rc_path(SOURCE / "assets" / name)}'
                               for resource_id, name in ((102, 'nav-lock-filled.ico'), (103, 'nav-sync-filled.ico')))
        # 单个 EXE 携带三份独立扩展，复制到另一台 Windows 后仍能从客户端开始安装。
        for resource_id, package in enumerate(write_browser_resources(target), 310):
            navigation += f'\n{resource_id} RCDATA {rc_path(package)}'
        for resource_id, license_name in ((204, 'LICENSE.txt'), (205, 'OpenSSL-LICENSE.txt'), (206, 'zlib-LICENSE.txt')):
            navigation += f'\n{resource_id} RCDATA {rc_path(ROOT / "Sources/SQLCipher" / license_name)}'
    # 服务端描述包含中文，资源编译器需按 UTF-8 读取，不依赖构建机的区域设置。
    resource.write_text(f'''
#pragma code_page(65001)
1 RT_MANIFEST {rc_path(SOURCE / 'app.manifest')}
101 ICON {rc_path(SOURCE / 'Gsync.ico')}
{navigation}
201 RCDATA {rc_path(SOURCE / 'JSON-LICENSE.txt')}
202 RCDATA {rc_path(ROOT / 'distribution/licenses/Gumbo-Apache-2.0.txt')}
203 RCDATA {rc_path(ROOT / 'LICENSE')}
1 VERSIONINFO
 FILEVERSION {major},{minor},{number},0
 PRODUCTVERSION {major},{minor},{number},0
 FILEFLAGSMASK 0x3fL
 FILEOS 0x40004L
 FILETYPE 1
BEGIN
 BLOCK "StringFileInfo"
 BEGIN
  BLOCK "040904B0"
  BEGIN
   VALUE "CompanyName", "GCSA"
   VALUE "FileDescription", "{description}"
   VALUE "FileVersion", "{version}.{number}"
   VALUE "ProductName", "Gsync"
   VALUE "ProductVersion", "{version}.{number}"
   VALUE "OriginalFilename", "{exe_name}"
  END
 END
 BLOCK "VarFileInfo"
 BEGIN
  VALUE "Translation", 0x0409, 1200
 END
END
'''.replace('RT_MANIFEST', '24'), encoding='utf-8')

    return resource


def verify_imports(objdump: str, staged: Path, extra_dlls: set[str]) -> set[str]:
    """链接后检查 PE 的实际导入，允许各程序声明使用的额外 Windows 系统库。"""
    listing = subprocess.check_output([objdump, '-p', str(staged)], text=True)
    allowed = {'advapi32.dll', 'bcrypt.dll', 'combase.dll', 'comctl32.dll', 'comdlg32.dll', 'crypt32.dll',
               'dwmapi.dll', 'gdi32.dll', 'gdiplus.dll', 'kernel32.dll', 'msvcrt.dll', 'ole32.dll', 'shell32.dll',
               'shlwapi.dll', 'user32.dll', 'uxtheme.dll', 'winhttp.dll', 'ws2_32.dll', 'wtsapi32.dll', 'xmllite.dll'}
    imports = {name.lower() for name in re.findall(r'DLL Name:\s+(\S+)', listing)}
    # Windows 10/11 自带 Universal CRT 的 API 集。工具链的 C++ 库和线程库始终静态链接。
    external = {name for name in imports - allowed - extra_dlls
                if not re.fullmatch(r'api-ms-win-(?:crt-[a-z]+-l1-1-0|core-winrt-(?:l1-1-0|string-l1-1-0))\.dll', name)}
    if not imports or external:
        raise ValueError(f'发现非系统依赖: {sorted(external)}')
    return imports


def publish(staged: Path, destination: Path) -> Path:
    """检查通过后原子替换固定入口；文件被占用时保留原版并明确报告失败。"""
    try:
        staged.replace(destination)
    except PermissionError as error:
        if os.name != 'nt' or error.winerror not in (5, 32) or not destination.is_file():
            raise
        raise SystemExit(f'无法更新 {destination}，请关闭占用该文件的程序并确认目录可写，然后重新构建。') from error
    return destination


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--legacy', action='store_true', help='构建原 Win32 界面及其历史验收工具')
    parser.add_argument('--tests', action='store_true', help='运行 Qt 交互验收；旧版模式另外构建其验收工具')
    options = parser.parse_args()
    if not options.legacy:
        import sys
        from windows_qt import build_qt
        build_qt(sys.modules[__name__], options.tests)
        return

    target = TARGET
    target.mkdir(parents=True, exist_ok=True)
    # 链接、依赖检查或发布失败时也清掉本次候选文件，输出目录只保留固定入口。
    with tempfile.TemporaryDirectory(prefix='.link-', dir=target) as staging:
        build(target, Path(staging), options.tests)


def build(target: Path, staging: Path, with_tests: bool) -> None:
    """在同卷临时目录链接客户端和服务；完成导入检查与可选测试工具编译后发布。"""
    exe_name = 'Gsync.exe'
    prefix = 'x86_64-w64-mingw32-'
    compiler_version, windres, objdump = select_mingw(prefix)
    version, number = bump('windows-x64')
    parts = version.split('.')
    if len(parts) != 2 or any(not part.isdigit() for part in parts) or not 1 <= number <= 65535:
        raise ValueError('Windows 文件版本必须为两段数字和有效的构建号')
    logs = target / 'logs'
    logs.mkdir(exist_ok=True)
    (logs / f'toolchain-{number}.log').write_text(compiler_version + '\n' + str(shutil.which(prefix+'g++')) + '\n', encoding='utf-8')
    resource = write_resource(exe_name, 'Gsync Windows', version, number)
    run([windres, '--input', str(resource), '--output', str(target / 'resource.o')], logs / f'resource-{number}.log')
    flags = ['-std=c++20', '-municode', '-DUNICODE', '-D_UNICODE', '-DNOMINMAX', '-D_WIN32_WINNT=0x0A00',
             '-O2', '-Wall', '-Wextra', '-Werror', '-finput-charset=UTF-8',
             '-I' + str(UNIFIED), '-I' + str(SOURCE / 'src')]
    libraries = ['-static', '-static-libgcc', '-static-libstdc++', '-s', '-lbcrypt', '-lcrypt32',
                 '-lole32', '-lruntimeobject', '-lwinhttp', '-lws2_32', '-lshlwapi', '-lxmllite', '-lcomctl32', '-lcomdlg32', '-luxtheme', '-ldwmapi', '-lgdiplus', '-lgdi32', '-lshell32', '-lwtsapi32']
    reader = ROOT / 'Sources/BookmarkReader'
    sql_include, sql_libraries = build_sqlcipher(target, prefix + 'gcc', logs / f'sqlcipher-{number}.log')
    flags.extend(['-DSQLITE_HAS_CODEC', '-I' + str(sql_include)])
    flags.append('-I' + str(reader / 'include'))
    reader_objects = []
    for source in sorted((reader / 'gumbo').glob('*.c')):
        output = target / ('gumbo-' + source.stem + '.o')
        run([prefix + 'gcc', '-std=gnu11', '-O2', '-c', str(source), '-o', str(output)], logs / f'gumbo-{source.stem}-{number}.log')
        reader_objects.append(str(output))
    for source in sorted(reader.glob('*.cpp')):
        output = target / (source.stem + '.o')
        run([prefix + 'g++', *flags, '-c', str(source), '-o', str(output)], logs / f'{source.stem}-{number}.log')
        reader_objects.append(str(output))
    objects = []
    for name in ('vault', 'dav', 'browser_setup', 'browser_bridge', 'windows_hello', 'bookmark_web', 'sql_vault',
                 'vault_wire', 'remote_vault', 'browser_credentials', 'main'):
        output = target / (name + '.o')
        source = (UNIFIED if name in ('sql_vault', 'remote_vault', 'vault_wire') else SOURCE / 'src') / (name + '.cpp')
        run([prefix + 'g++', *flags, '-c', str(source), '-o', str(output)],
            logs / f'{name}-{number}.log')
        objects.append(str(output))
    libraries = reader_objects + sql_libraries + libraries
    staged = staging / exe_name
    run([prefix + 'g++', '-municode', '-mwindows', *objects, str(target / 'resource.o'),
         *libraries, '-o', str(staged)], logs / f'link-{number}.log')

    imports = verify_imports(objdump, staged, set())
    dav_name = 'Gsync-Server.exe'
    dav_resource = write_resource(dav_name, 'Gsync 同步服务', version, number)
    dav_res_obj = target / 'webdav-resource.o'
    run([windres, '--input', str(dav_resource), '--output', str(dav_res_obj)], logs / f'webdav-resource-{number}.log')
    dav_objects = []
    for module in ('server', 'shared_directories', 'requests', 'tray', 'fixture', 'window'):
        obj = target / f'webdav-{module}.o'
        run([prefix + 'g++', *flags, '-c', str(SOURCE / 'webdav' / (module + '.cpp')), '-o', str(obj)],
            logs / f'webdav-{module}-{number}.log')
        dav_objects.append(str(obj))
    dav_staged = staging / dav_name
    run([prefix + 'g++', '-municode', '-mwindows', *dav_objects, objects[0], str(dav_res_obj),
         '-static', '-s', '-lhttpapi', '-liphlpapi', '-lws2_32', '-lbcrypt', '-lcrypt32', '-ldwmapi',
         '-lshell32', '-lcomctl32', '-luxtheme', '-lgdiplus', '-lgdi32', '-limm32', '-lole32', '-luuid', '-o', str(dav_staged)], logs / f'webdav-link-{number}.log')
    dav_imports = verify_imports(objdump, dav_staged, {'httpapi.dll', 'iphlpapi.dll', 'imm32.dll'})
    if with_tests:
        run([prefix + 'g++', *flags, str(SOURCE / 'tests/apple_abi_check.cpp'), str(UNIFIED / 'apple_bridge.cpp'),
             *objects[:2], str(target/'remote_vault.o'), str(target/'sql_vault.o'), str(target/'vault_wire.o'),
             str(target/'browser_credentials.o'), *libraries, '-o', str(target/'AppleAbiCheck.exe')],
            logs / f'apple-abi-tests-{number}.log')
        run([prefix + 'g++', *flags, str(SOURCE / 'tests' / 'remote_vault_check.cpp'), *objects[:2],
             str(target / 'remote_vault.o'), str(target / 'sql_vault.o'), str(target / 'vault_wire.o'), str(target / 'browser_credentials.o'),
             *libraries, '-o', str(target / 'RemoteVaultCheck.exe')],
            logs / f'remote-vault-tests-{number}.log')
        run([prefix + 'g++', *flags, str(SOURCE / 'tests' / 'unified_vault_check.cpp'),
             objects[0], str(target / 'sql_vault.o'), str(target / 'vault_wire.o'), str(target / 'browser_credentials.o'),
             *libraries, '-o', str(target / 'UnifiedVaultCheck.exe')],
            logs / f'unified-vault-tests-{number}.log')
        # GUI 验收与产品使用同一 DPI 清单和 v6 公共控件，否则向导按钮不会走 NM_CUSTOMDRAW。
        manifest_rc = target / 'control-render-manifest.rc'
        manifest_rc.write_text(f'1 24 {rc_path(SOURCE / "app.manifest")}\n', encoding='utf-8')
        manifest_obj = target / 'control-render-manifest.o'
        run([windres, '--input', str(manifest_rc), '--output', str(manifest_obj)], logs / f'control-render-manifest-{number}.log')
        run([prefix + 'g++', *flags, str(SOURCE / 'tests' / 'control_render_check.cpp'),
             str(manifest_obj), '-static', '-s', '-lcomctl32', '-luxtheme', '-ldwmapi', '-lgdiplus', '-lgdi32', '-o', str(target / 'ControlRenderCheck.exe')],
            logs / f'control-render-tests-{number}.log')
        run([prefix + 'g++', '-std=c++20', '-O2', '-Wall', '-Wextra', '-Werror', '-static',
             str(SOURCE / 'tests' / 'webdav_address_check.cpp'), '-o', str(target / 'WebDavAddressCheck.exe')],
            logs / f'webdav-address-tests-{number}.log')
        # 浏览器往返验收须生成当前客户端可实际解锁的统一保险库。
        run([prefix + 'g++', *flags, str(SOURCE / 'tests' / 'vault_check.cpp'), *objects[:2],
             str(target / 'sql_vault.o'), str(target / 'vault_wire.o'), str(target / 'browser_credentials.o'),
             str(target / 'windows_hello.o'), str(target / 'browser_setup.o'), str(target / 'resource.o'),
             *libraries, '-o', str(target / 'VaultCheck.exe')], logs / f'tests-{number}.log')
        run([prefix + 'g++', *flags, str(SOURCE / 'tests' / 'bookmark_web_check.cpp'),
             *objects[:2], str(target / 'bookmark_web.o'), *libraries, '-o', str(target / 'BookmarkWebCheck.exe')],
            logs / f'web-tests-{number}.log')
        capture = target / 'capture-main.o'
        run([prefix + 'g++', *flags, '-DPBSYNC_UI_CAPTURE', '-c', str(SOURCE / 'src' / 'main.cpp'),
             '-o', str(capture)], logs / f'capture-{number}.log')
        run([prefix + 'g++', '-municode', '-mwindows', *objects[:-1], str(capture), str(target / 'resource.o'),
             *libraries, '-o', str(target / 'WindowCheck.exe')], logs / f'capture-link-{number}.log')
    destination = publish(staged, target / exe_name)
    dav_destination = publish(dav_staged, target / dav_name)
    (target / 'imports.txt').write_text('\n'.join(sorted(imports)) + '\n', encoding='utf-8')
    print(f'Windows Ver {version} ({number}) {destination}')
    (target / 'webdav-imports.txt').write_text('\n'.join(sorted(dav_imports)) + '\n', encoding='utf-8')
    print(f'Gsync Server Ver {version} ({number}) {dav_destination}')


if __name__ == '__main__':
    main()
