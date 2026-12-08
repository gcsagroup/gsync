#!/usr/bin/env python3
"""用同一 MinGW-w64 工具链构建原生 PBsync 与 WebDAV 服务，按需另行编译验收工具。"""
from __future__ import annotations

import argparse
import hashlib
import os
from pathlib import Path
import re
import shutil
import subprocess
import urllib.request

from build import ROOT, BUILD, bump, run
from windows_browser_resources import write_browser_resources
from windows_sqlcipher import build_sqlcipher

TARGET = BUILD / 'windows'
SOURCE = ROOT / 'apps' / 'Windows'
JSON_URL = 'https://raw.githubusercontent.com/nlohmann/json/v3.12.0/single_include/nlohmann/json.hpp'
JSON_SHA256 = 'aaf127c04cb31c406e5b04a63f1ae89369fccde6d8fa7cdda1ed4f32dfc5de63'

def select_mingw(prefix: str) -> str:
    """在本机候选目录中选取版本最高且包含 x64 C/C++ 和二进制工具的 MinGW；不改系统 PATH。"""
    if os.name == 'nt':
        candidates = [Path(p) for p in os.get_exec_path() if p]
        candidates += list(Path('C:/Qt/Tools').glob('mingw*_64/bin'))
        candidates += [Path('C:/msys64') / name / 'bin' for name in ('ucrt64', 'mingw64')]
        available = []
        for directory in dict.fromkeys(candidates):
            cc = directory / (prefix + 'gcc.exe')
            cxx = directory / (prefix + 'g++.exe')
            if not cc.is_file() or not cxx.is_file():
                continue
            if not all(any((directory / (p + tool + '.exe')).is_file() for p in (prefix,''))
                       for tool in ('windres','objdump')):
                continue
            version = subprocess.check_output([str(cxx), '-dumpfullversion'], text=True).strip()
            if re.fullmatch(r'\d+(?:\.\d+)*', version):
                available.append((tuple(map(int, version.split('.'))), directory))
        if not available:
            raise SystemExit('未找到完整的本机 MinGW-w64 x64 工具链')
        directory = max(available, key=lambda entry: entry[0])[1]
        os.environ['PATH'] = str(directory) + os.pathsep + os.environ.get('PATH','')
    return subprocess.check_output([prefix + 'g++','--version'],text=True).splitlines()[0]


def get_json() -> Path:
    header = TARGET / 'deps' / 'json.hpp'
    header.parent.mkdir(parents=True, exist_ok=True)
    if not header.is_file():
        with urllib.request.urlopen(JSON_URL, timeout=30) as response:
            contents = response.read(2_000_000)
        if hashlib.sha256(contents).hexdigest() != JSON_SHA256:
            raise ValueError('JSON 编译头文件校验失败')
        header.write_bytes(contents)
    elif hashlib.sha256(header.read_bytes()).hexdigest() != JSON_SHA256:
        raise ValueError('本地 JSON 编译头文件校验失败')
    return header


def rc_path(path: Path) -> str:
    return '"' + path.as_posix().replace('"', '\\"') + '"'


def write_resource(exe_name: str, description: str, version: str, number: int) -> Path:
    """同一模板生成两个原生程序的图标、DPI 清单、许可与各自的版本信息。"""
    major, minor = map(int, version.split('.'))
    resource = TARGET / (Path(exe_name).stem + '.rc')
    # 实心导航图标仅嵌入客户端，任务栏和文件图标仍使用资源 101。
    navigation = ''
    if exe_name == 'PBsync.exe':
        navigation = '\n'.join(f'{resource_id} ICON {rc_path(SOURCE / "assets" / name)}'
                               for resource_id, name in ((102, 'nav-lock-filled.ico'), (103, 'nav-sync-filled.ico')))
        # 单个 EXE 携带三份独立扩展，复制到另一台 Windows 后仍能从客户端开始安装。
        for resource_id, package in enumerate(write_browser_resources(TARGET), 310):
            navigation += f'\n{resource_id} RCDATA {rc_path(package)}'
        for resource_id, license_name in ((204, 'LICENSE.txt'), (205, 'OpenSSL-LICENSE.txt'), (206, 'zlib-LICENSE.txt')):
            navigation += f'\n{resource_id} RCDATA {rc_path(ROOT / "Sources/SQLCipher" / license_name)}'
    resource.write_text(f'''
1 RT_MANIFEST {rc_path(SOURCE / 'app.manifest')}
101 ICON {rc_path(SOURCE / 'PBsync.ico')}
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
   VALUE "ProductName", "PBsync"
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


def publish(staged: Path, name: str, version: str, number: int) -> Path:
    """运行中的 EXE 在 Windows 可能被占用；保留该进程并交付已检查的同版本独立文件。"""
    destination = TARGET / name
    try:
        staged.replace(destination)
    except PermissionError as error:
        if os.name != 'nt' or error.winerror not in (5, 32) or not destination.is_file():
            raise
        destination = TARGET / f'{Path(name).stem}-{version}.{number}.exe'
        staged.replace(destination)
    return destination


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--tests', action='store_true', help='另外构建远程机验收工具')
    options = parser.parse_args()

    target = TARGET
    target.mkdir(parents=True, exist_ok=True)
    exe_name = 'PBsync.exe'
    prefix = 'x86_64-w64-mingw32-'
    compiler_version = select_mingw(prefix)
    # 原生 MinGW 的二进制工具常用无前缀文件名；交叉编译仍只用目标工具链。
    windres = shutil.which(prefix + 'windres') or (os.name == 'nt' and shutil.which('windres'))
    objdump = shutil.which(prefix + 'objdump') or (os.name == 'nt' and shutil.which('objdump'))
    if not all((shutil.which(prefix + 'gcc'), shutil.which(prefix + 'g++'), windres, objdump)):
        raise SystemExit('缺少 Windows x64 MinGW-w64 编译器或二进制工具')
    header = get_json()
    version, number = bump('windows-x64')
    parts = version.split('.')
    if len(parts) != 2 or any(not part.isdigit() for part in parts) or not 1 <= number <= 65535:
        raise ValueError('Windows 文件版本必须为两段数字和有效的构建号')
    logs = target / 'logs'
    logs.mkdir(exist_ok=True)
    (logs / f'toolchain-{number}.log').write_text(compiler_version + '\n' + str(shutil.which(prefix+'g++')) + '\n', encoding='utf-8')
    resource = write_resource(exe_name, 'PBsync Windows', version, number)
    run([windres, '--input', str(resource), '--output', str(target / 'resource.o')], logs / f'resource-{number}.log')
    flags = ['-std=c++20', '-municode', '-DUNICODE', '-D_UNICODE', '-DNOMINMAX', '-D_WIN32_WINNT=0x0A00',
             '-O2', '-Wall', '-Wextra', '-Werror', '-finput-charset=UTF-8',
             '-I' + str(header.parent), '-I' + str(SOURCE / 'src')]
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
        run([prefix + 'g++', *flags, '-c', str(SOURCE / 'src' / (name + '.cpp')), '-o', str(output)],
            logs / f'{name}-{number}.log')
        objects.append(str(output))
    libraries = reader_objects + sql_libraries + libraries
    staged = target / f'PBsync-{number}.tmp.exe'
    run([prefix + 'g++', '-municode', '-mwindows', *objects, str(target / 'resource.o'),
         *libraries, '-o', str(staged)], logs / f'link-{number}.log')

    imports = verify_imports(objdump, staged, set())
    dav_name = 'PBsync-WebDAV.exe'
    dav_resource = write_resource(dav_name, 'PBsync WebDAV', version, number)
    dav_res_obj = target / 'webdav-resource.o'
    run([windres, '--input', str(dav_resource), '--output', str(dav_res_obj)], logs / f'webdav-resource-{number}.log')
    dav_objects = []
    for module in ('server', 'requests', 'tray', 'fixture', 'window'):
        obj = target / f'webdav-{module}.o'
        run([prefix + 'g++', *flags, '-c', str(SOURCE / 'webdav' / (module + '.cpp')), '-o', str(obj)],
            logs / f'webdav-{module}-{number}.log')
        dav_objects.append(str(obj))
    dav_staged = target / f'PBsync-WebDAV-{number}.tmp.exe'
    run([prefix + 'g++', '-municode', '-mwindows', *dav_objects, objects[0], str(dav_res_obj),
         '-static', '-s', '-lhttpapi', '-liphlpapi', '-lws2_32', '-lbcrypt', '-lcrypt32', '-ldwmapi',
         '-lshell32', '-lcomctl32', '-lgdiplus', '-lgdi32', '-limm32', '-lole32', '-luuid', '-o', str(dav_staged)], logs / f'webdav-link-{number}.log')
    dav_imports = verify_imports(objdump, dav_staged, {'httpapi.dll', 'iphlpapi.dll', 'imm32.dll'})
    if options.tests:
        run([prefix + 'g++', *flags, str(SOURCE / 'tests' / 'remote_vault_check.cpp'), *objects[:2],
             str(target / 'remote_vault.o'), str(target / 'vault_wire.o'), str(target / 'browser_credentials.o'),
             *libraries, '-o', str(target / 'RemoteVaultCheck.exe')],
            logs / f'remote-vault-tests-{number}.log')
        run([prefix + 'g++', *flags, str(SOURCE / 'tests' / 'unified_vault_check.cpp'),
             objects[0], str(target / 'sql_vault.o'), str(target / 'vault_wire.o'), str(target / 'browser_credentials.o'),
             *libraries, '-o', str(target / 'UnifiedVaultCheck.exe')],
            logs / f'unified-vault-tests-{number}.log')
        # 真彩位图验收直接复用两个窗口的控件绘制路径，不依赖显示器或用户的桌面缩放。
        run([prefix + 'g++', *flags, str(SOURCE / 'tests' / 'control_render_check.cpp'),
             '-static', '-s', '-luxtheme', '-lgdiplus', '-lgdi32', '-o', str(target / 'ControlRenderCheck.exe')],
            logs / f'control-render-tests-{number}.log')
        run([prefix + 'g++', '-std=c++20', '-O2', '-Wall', '-Wextra', '-Werror', '-static',
             str(SOURCE / 'tests' / 'webdav_address_check.cpp'), '-o', str(target / 'WebDavAddressCheck.exe')],
            logs / f'webdav-address-tests-{number}.log')
        run([prefix + 'g++', *flags, str(SOURCE / 'tests' / 'vault_check.cpp'), *objects[:2],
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
    destination = publish(staged, exe_name, version, number)
    dav_destination = publish(dav_staged, dav_name, version, number)
    (target / 'imports.txt').write_text('\n'.join(sorted(imports)) + '\n', encoding='utf-8')
    print(f'Windows Ver {version} ({number}) {destination}')
    (target / 'webdav-imports.txt').write_text('\n'.join(sorted(dav_imports)) + '\n', encoding='utf-8')
    print(f'WebDAV Ver {version} ({number}) {dav_destination}')


if __name__ == '__main__':
    main()
