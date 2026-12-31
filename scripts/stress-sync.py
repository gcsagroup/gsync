#!/usr/bin/env python3
"""在 macOS 以两个临时配置测量固定 CLI。只在所有同步与导出检查成功后写入统计。"""
import csv
import json
import os
import re
import subprocess
import tempfile
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


def measure(rows, stage, *args):
    """读取 macOS time -l 的字节峰值。只记录计数和布尔回执，不把原始 CLI 文本写进报告。"""
    start = time.monotonic()
    process = subprocess.run(
        ['/usr/bin/time', '-l', str(ROOT / 'build/pbsync'), *map(str, args)],
        capture_output=True, text=True, encoding='utf-8', check=True,
        env={**os.environ, 'PBSYNC_PASSWORD': 'SYNTHETIC-SCALE-LOCAL-ONLY'})
    peak = re.search(r'(\d+)\s+maximum resident set size', process.stderr)
    result = json.loads(process.stdout)
    if not peak or not isinstance(result, dict):
        raise ValueError(f'{stage} 缺少有效的峰值或命令回执')
    rows.append(dict(stage=stage, seconds=round(time.monotonic() - start, 3),
                     peakMiB=round(int(peak[1]) / 1048576, 1),
                     result={k: v for k, v in result.items() if type(v) in (bool, int)}))
    return result


def generate(path, kind, count, changed=False):
    """逐行生成固定合成数据，避免在内存中同时拼接全部输入和中间字符串。"""
    with path.open('w', encoding='utf-8', newline='') as output:
        if kind == 'bookmarks':
            output.write('<!DOCTYPE NETSCAPE-Bookmark-file-1>\n<DL><p>\n')
            for i in range(count):
                output.write(f'<DT><A HREF="https://example.invalid/{i}">收藏 {i}</A>\n')
            output.write('</DL><p>')
        else:
            output.write('name,url,username,password\n')
            for i in range(count):
                output.write(f'条目{i},https://example.invalid/{i},user{i},SYNTHETIC-{int(changed)}\n')


def verify_export(path, count, changed):
    """逐行消费期望值，重复行即使内容相同也不能当成一次完整还原。"""
    remaining = {f'user{i}': f'SYNTHETIC-{int(i < changed)}' for i in range(count)}
    with path.open(encoding='utf-8-sig', newline='') as source:
        for row in csv.DictReader(source):
            user = row.get('username')
            if user not in remaining or row.get('password') != remaining.pop(user):
                raise ValueError('导出账号重复、未知或版本不符')
    if remaining:
        raise ValueError('导出缺少账号')


def exercise(base, run):
    """在临时目录完成两端回读。执行命令不能依赖 assert，Python 优化模式也必须逐阶段验证。"""
    def check(stage, expected, *args):
        reply = run(stage, *args)
        for field, value in expected.items():
            if type(reply.get(field)) is not type(value) or reply[field] != value:
                raise ValueError(f'{stage} 回执字段 {field} 不符')

    for kind, count in [('bookmarks', 10000), ('vault', 5000)]:
        folder = base / kind
        folder.mkdir()
        a, b = folder / 'a/local.gsync', folder / 'b/local.gsync'
        remote, source = folder / 'remote', folder / 'input'
        check(kind + ' 创建', {'created': True}, 'create', '--file', a, '--kind', kind,
              '--recovery-out', a.with_suffix('.recovery'))
        fmt = 'html' if kind == 'bookmarks' else 'csv'
        generate(source, kind, count)
        check(kind + ' 导入', {'changed': count}, 'import', '--file', a, '--input', source, '--format', fmt)
        check(kind + ' 首次同步', {'pending': 0}, 'sync', '--file', a, '--folder', remote)
        check(kind + ' 第二设备首读', {'items': count}, 'connect', '--file', b, '--folder', remote)
        if kind != 'vault':
            continue
        changed = 1000
        generate(source, kind, changed, changed=True)
        check('离线修改', {'changed': changed}, 'import', '--file', a, '--input', source, '--format', fmt)
        check('补传 1000 个离线版本', {'uploaded': changed, 'pending': 0}, 'sync', '--file', a, '--folder', remote)
        check('第二设备合并', {'downloaded': changed, 'pending': 0}, 'sync', '--file', b, '--folder', remote)
        check('无变化时重读历史', {'pending': 0}, 'sync', '--file', b, '--folder', remote)
        check('第二设备最终回读', {'items': count, 'revisions': count + changed, 'deleted': 0}, 'inspect', '--file', b)
        result = base / 'restored.csv'
        check('第二设备导出比对', {'exported': True}, 'export', '--file', b,
              '--output', result, '--format', 'csv', '--allow-plaintext')
        verify_export(result, count, changed)


if __name__ == '__main__':
    rows = []
    with tempfile.TemporaryDirectory(prefix='pbsync-scale-') as tmp:
        exercise(Path(tmp), lambda *args: measure(rows, *args))
    output = ROOT / 'build/f10-f12'
    output.mkdir(exist_ok=True)
    (output / 'scale.json').write_text(json.dumps(rows, ensure_ascii=False, indent=2) + '\n', encoding='utf-8')
    print(json.dumps(rows, ensure_ascii=False))
