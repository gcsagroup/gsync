#!/usr/bin/env python3
"""从固定路径的已验证 Mac 候选生成只含 App 的本地只读安装镜像。"""
import os
from pathlib import Path
import plistlib
import re
import subprocess
import tempfile

import build


def _candidate_name(app):
    """按候选自身的版本校验主包及扩展，拒绝将任意元数据拼接到发布路径。"""
    info = plistlib.loads((app / 'Contents/Info.plist').read_bytes())
    version = info.get('CFBundleShortVersionString')
    number = info.get('CFBundleVersion')
    if not all(isinstance(value, str) and re.fullmatch(r'[0-9]+(?:\.[0-9]+)*', value)
               for value in (version, number)):
        raise ValueError('候选版本号无效')
    build.verify_product(app, 'mac', version, number)
    return f'PB Sync-Mac-{version}-{number}'


def package():
    """只校验实际装入镜像的暂存副本，验证成功后才在同一文件系统替换旧镜像。"""
    app = build.BUILD / 'PB Sync.app'
    out = build.BUILD / 'distribution'
    out.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(dir=out) as tmp:
        stage = Path(tmp) / 'image'
        stage.mkdir()
        candidate = stage / app.name
        subprocess.run(['ditto', app, candidate], check=True)
        connector = candidate / 'Contents/Resources/pbsync-connector'
        if (connector.is_symlink() or not connector.is_file() or not connector.stat().st_size
                or not os.access(connector, os.X_OK)):
            raise SystemExit('缺少可执行的包内连接器')
        name = _candidate_name(candidate)
        subprocess.run(['codesign', '--verify', '--deep', '--strict', candidate], check=True)
        pending = Path(tmp) / 'candidate.dmg'
        subprocess.run(['hdiutil', 'create', '-volname', name, '-srcfolder', stage,
                        '-format', 'UDZO', pending], check=True)
        subprocess.run(['hdiutil', 'verify', pending], check=True)
        return pending.replace(out / (name + '.dmg'))


if __name__ == '__main__':
    print(package())
