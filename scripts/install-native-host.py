#!/usr/bin/env python3
"""为指定测试浏览器安装本机通信清单。需明确浏览器及扩展 ID，不接触收藏夹数据。"""
import argparse
import json
import os
import re
import shlex
import tempfile
from contextlib import ExitStack
from pathlib import Path


def stage(stack, path, text, mode):
    """在目标目录写完并收紧权限，再允许替换。异常退出仅清理本次创建的临时文件。"""
    with tempfile.NamedTemporaryFile(dir=path.parent, delete=False) as output:
        pending = Path(output.name)
        stack.callback(pending.unlink, missing_ok=True)
        output.write(text.encode('utf-8'))
    os.chmod(pending, mode)
    return pending


def install(profile, browser, caller, bookmark_profile, directory):
    """仅更新指定配置。清单是浏览器入口，最后发布，避免新入口指向半写入的启动器。"""
    launcher = profile / f'native-host-{browser}.sh'
    allowed_path = profile / 'allowed-native-callers.json'
    path = directory / 'com.gcsa.pbsync.json'
    manifest = {'name': 'com.gcsa.pbsync', 'description': 'PB Sync 加密本机通信',
                'path': str(launcher), 'type': 'stdio'}
    manifest['allowed_extensions' if browser == 'firefox' else 'allowed_origins'] = [caller]
    if any(file.is_symlink() for file in (path, launcher, allowed_path)):
        raise SystemExit('安装目标为符号链接，未修改配置。')
    if path.exists() and json.loads(path.read_text(encoding='utf-8')) != manifest:
        raise SystemExit('已有不同清单，未覆盖。请另选验收目录或先保留现有配置。')
    allowed = json.loads(allowed_path.read_text(encoding='utf-8')) if allowed_path.exists() else []
    if not isinstance(allowed, list) or not all(isinstance(value, str) for value in allowed):
        raise SystemExit('已有调用方列表无效，未修改配置。')
    if caller not in allowed:
        allowed.append(caller)

    # Firefox 将扩展 ID 放在第二个参数，且不通过 Chromium 的书签目录写回。
    argument = '${2:-}' if browser == 'firefox' else '${1:-}'
    command = [str(ROOT / 'build/pbsync'), 'native-host', '--profile', str(profile)]
    if bookmark_profile and browser != 'firefox':
        command.extend(['--bookmark-profile', str(bookmark_profile.resolve())])
    script = f'#!/bin/sh\nexec {shlex.join(command)} --caller "{argument}"\n'
    profile.mkdir(parents=True, exist_ok=True)
    directory.mkdir(parents=True, exist_ok=True)
    with ExitStack() as stack:
        files = [
            (launcher, stage(stack, launcher, script, 0o700)),
            (allowed_path, stage(stack, allowed_path, json.dumps(allowed), 0o600)),
            (path, stage(stack, path, json.dumps(manifest, ensure_ascii=False, indent=2) + '\n', 0o600)),
        ]
        for target, pending in files:
            pending.replace(target)
    return path


ROOT = Path(__file__).resolve().parents[1]
PATHS = {'chrome': 'Google/Chrome/NativeMessagingHosts', 'edge': 'Microsoft Edge/NativeMessagingHosts',
         'firefox': 'Mozilla/NativeMessagingHosts'}


def main():
    """从明确选择的浏览器和扩展身份生成本机调用规则。"""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--browser', choices=[*PATHS, 'aegis'], required=True)
    parser.add_argument('--extension-id', required=True)
    parser.add_argument('--profile', type=Path, required=True)
    parser.add_argument('--manifest-dir', type=Path)
    parser.add_argument('--bookmark-profile', type=Path, help='日常浏览器配置目录，用于核对书签标识；省略时由扩展写回。')
    args = parser.parse_args()
    if args.browser == 'firefox':
        if not re.fullmatch(r'[A-Za-z0-9@._{}-]{3,128}', args.extension_id):
            raise SystemExit('Firefox 扩展 ID 格式无效')
        caller = args.extension_id
    else:
        if not re.fullmatch('[a-p]{32}', args.extension_id):
            raise SystemExit('Chromium 扩展 ID 格式无效')
        caller = f'chrome-extension://{args.extension_id}/'
    if args.browser == 'aegis' and not args.manifest_dir:
        raise SystemExit('Aegis 需明确 --manifest-dir，不能猜测其他项目配置路径')
    directory = args.manifest_dir or Path.home() / 'Library/Application Support' / PATHS[args.browser]
    print(install(args.profile.resolve(), args.browser, caller, args.bookmark_profile, directory))


if __name__ == '__main__':
    main()
