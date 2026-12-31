"""内部源码包的文件选择和回读校验。仅枚举构建与验证输入，导入本模块不创建候选或安装依赖。"""
from pathlib import Path
from zipfile import ZipFile


# 每个模式都必须命中。Xcode 工程由 project.yml 生成，连接器产物由打包环境生成。
PATTERNS = {
    '.': ('LICENSE', 'VERSION', 'BUILD_NUMBER', 'Package.swift', 'Package.resolved'),
    'Sources': ('*/*.swift', 'BookmarkReader/*.cpp', 'BookmarkReader/*.hpp',
                'BookmarkReader/include/*.h', 'BookmarkReader/gumbo/*.[ch]'),
    'Sources/SQLCipher': ('sqlite3.c', 'include/sqlite3.h', '*.txt', 'README.md'),
    'Sources/UnifiedVault': ('*.cpp', '*.hpp', '*.mm', 'include/*.h', '*.txt'),
    'Sources/VaultFormat': ('*.sql',),
    'apps/Apple': ('project.yml', 'CredentialProvider/*.swift', 'Resources/*.plist', 'Resources/*.entitlements'),
    'apps/Apple/Resources/VaultLanding.xcassets': ('Contents.json', '*.imageset/Contents.json', '*.imageset/*.svg'),
    'assets': ('branding/gsync.png', 'mobile/PBsyncActions.ttf'),
    'Tests': ('*.py', '*.mjs', '*Tests/*.swift'),
    'scripts': ('*.py',),
    'services/local': ('*.py',),
    'extensions/browser': ('*.mjs', '*.js', '*.html', '*.css', 'manifest.json', 'icons/*.png'),
    'extensions/bookmarks-only': ('*.mjs', 'popup.html', 'manifest.json'),
    'extensions/windows-bookmarks': ('*.mjs', 'popup.html', 'identities.json'),
    # 统一测试在非 Windows 主机上也会直接加载这些浏览器和 Qt 脚本。
    'apps/Windows/tests': ('browser_connection_check.mjs', 'browser_credentials_check.mjs'),
    'apps/Windows/qt/qml': ('BookmarkFilters.js', 'BookmarkTree.js', 'PathDisplay.js'),
    # PDF 字层测试直接读取 Android 离线渲染脚本，无需设备或 Android SDK。
    'apps/Portable/android/src/main/res/raw': ('pdf_text_layout.js',),
    'tools/format-check': ('dotnet/FormatCheck.csproj', 'dotnet/Program.cs', 'java/FormatCheck.java'),
    'tools/connectors': ('connector.py', 'requirements*.txt'),
    'fixtures': ('README.md', 'bookmarks.html', 'logins.csv', 'synthetic.1pux', 'keepassxc-3.1.kdbx',
                 'safari-zh-simulator.zip', 'format-v1/expected.json', 'format-v1/synthetic-v1.gsync'),
    'distribution': ('BUILD.md', 'open-gates.json', 'licenses/*.txt'),
}


def source_files(root: Path) -> list[Path]:
    """按白名单返回绝对路径。缺失必需输入或路径被重定向时在读取文件内容前失败。"""
    root = root.resolve(strict=True)
    result = []
    for directory, patterns in PATTERNS.items():
        for pattern in patterns:
            matches = sorted((root / directory).glob(pattern))
            if not matches:
                raise ValueError(f'缺少源码包输入：{directory}/{pattern}')
            for path in matches:
                # 仅检查文件本身会遗漏父目录符号链接和 Windows 目录联接。
                if not path.is_file() or path.resolve(strict=True) != path:
                    raise ValueError(f'无法归档输入：{path.relative_to(root)}')
                result.append(path)
    return result


def verify_archive(archive: ZipFile, inputs: dict[str, bytes]) -> None:
    """要求每个归档名恰好出现一次。完整读取条目时 zipfile 同时核对 CRC，无需重复解压。"""
    names = archive.namelist()
    if len(names) != len(inputs) or set(names) != inputs.keys():
        raise ValueError('源码包条目缺失、多余或重复')
    for name, expected in inputs.items():
        if archive.read(name) != expected:
            raise ValueError('源码包回读不一致：' + name)
