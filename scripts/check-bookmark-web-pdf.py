#!/usr/bin/env python3
"""回读网页工具从 Tests/bookmark_web_fixture.py 导出的多页 PDF。需要 pdftoppm 和 Pillow。"""
import argparse
import subprocess
import tempfile
from contextlib import closing
from pathlib import Path

from PIL import Image


def check_text(path):
    """以 PDF 阅读器读取原始字符，形近字、重复文字层或旧版图片 PDF 都应失败。"""
    import pypdfium2

    with pypdfium2.PdfDocument(path) as document:
        pages = []
        for index in range(len(document)):
            with closing(document[index]) as page, closing(page.get_textpage()) as text:
                pages.append(text.get_text_bounded())
    if not all(text.strip() for text in pages):
        raise ValueError(f'{path.name} 存在无法选取文字的页')
    for expected in ('海上日记', '中文正文', 'def tide():', '日月山水', '⽇⽉⼭⽔', '𠮷野', '跨样式 保留 原文'):
        if expected not in pages[0]:
            raise ValueError(f'{path.name} 首页未能原样复制「{expected}」')
    text = '\n'.join(pages)
    if text.count('Offline page content.') != 85 or text.count('海上日记') != 1:
        raise ValueError(f'{path.name} 跨页文字有重复或遗漏')
    if '最后一行 END' not in pages[-1] or '隐藏选区标记' in text:
        raise ValueError(f'{path.name} 可选文字与页面可见内容不符')


def check(path):
    with tempfile.TemporaryDirectory() as folder:
        subprocess.run(['pdftoppm', '-scale-to', '760', '-png', str(path), str(Path(folder) / 'page')], check=True)
        pages = sorted(Path(folder).glob('page-*.png'), key=lambda f: int(f.stem.split('-')[-1]))
        if len(pages) < 2:
            raise ValueError(f'{path.name} 未生成多页')
        for index, page in enumerate(pages):
            with Image.open(page) as image:
                rgb = image.convert('RGB')
                colors = rgb.getcolors(rgb.width * rgb.height)
            ink = sum(count for count, color in colors if min(color) < 185)
            if ink < 120:
                raise ValueError(f'{path.name} 第 {index + 1} 页为空')
            if index == 0:
                # 合成页的蓝色标题和双色插图来自外置 CSS 和 PNG。
                for expected in [(54, 80, 163), (21, 188, 164), (255, 118, 59)]:
                    pixels = sum(count for count, color in colors
                                 if max(abs(a - b) for a, b in zip(expected, color)) < 16)
                    if pixels < 15:
                        raise ValueError(f'{path.name} 首页缺少样式或配图 {expected}')
            if index == len(pages) - 1:
                # 合成页末尾只有来源链接带蓝色。仅检查有文字会漏掉末页裁剪错误。
                blue = sum(count for count, (r, g, b) in colors if b > 210 and b - max(r, g) > 80)
                if blue < 15:
                    raise ValueError(f'{path.name} 末尾来源链接被裁剪')
        return len(pages)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--searchable', action='store_true', help='另用 pypdfium2 核对中文、代码和跨页选区')
    parser.add_argument('pdf', type=Path, nargs='+', help='合成长文的 PDF')
    args = parser.parse_args()
    for file in args.pdf:
        count = check(file)
        if args.searchable:
            check_text(file)
        print(f'{file.name} 通过，共 {count} 页')
