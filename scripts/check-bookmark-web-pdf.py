#!/usr/bin/env python3
"""回读固定长文样本的多页 PDF。渲染使用 pdftoppm 和 Pillow，可选的文字核对使用 pypdfium2。"""
import argparse
import subprocess
import tempfile
from contextlib import closing
from pathlib import Path


def check_text(path, rendered_pages=None):
    """逐页核对选区与渲染页数，不保留整篇正文。只适用于 bookmark_web_fixture 的长文样本。"""
    import pypdfium2

    with pypdfium2.PdfDocument(path) as document:
        count = len(document)
        if count < 2 or (rendered_pages is not None and count != rendered_pages):
            raise ValueError(f'{path.name} 文字页数与多页渲染结果不符')
        paragraphs = titles = 0
        for index in range(count):
            with closing(document[index]) as page, closing(page.get_textpage()) as text:
                content = text.get_text_bounded()
            if not content.strip():
                raise ValueError(f'{path.name} 第 {index + 1} 页无法选取文字')
            if index == 0:
                for expected in ('海上日记', '中文正文', 'def tide():', '日月山水', '⽇⽉⼭⽔', '𠮷野', '跨样式 保留 原文'):
                    if expected not in content:
                        raise ValueError(f'{path.name} 首页未能原样复制「{expected}」')
            # 末行只允许在最后一页出现一次，防止分页时重复绘制尾部选区。
            if '隐藏选区标记' in content or content.count('最后一行 END') != int(index == count - 1):
                raise ValueError(f'{path.name} 第 {index + 1} 页可选文字与可见内容不符')
            paragraphs += content.count('Offline page content.')
            titles += content.count('海上日记')
    if paragraphs != 85 or titles != 1:
        raise ValueError(f'{path.name} 跨页文字有重复或遗漏')


def check(path):
    """检查渲染页的内容、样式与末尾链接，返回实际读到的连续页数。"""
    from PIL import Image

    with tempfile.TemporaryDirectory() as folder:
        subprocess.run(['pdftoppm', '-scale-to', '760', '-png', str(path), str(Path(folder) / 'page')], check=True)
        pages = sorted(Path(folder).glob('page-*.png'), key=lambda f: int(f.stem.split('-')[-1]))
        if len(pages) < 2:
            raise ValueError(f'{path.name} 未生成多页')
        for index, page in enumerate(pages):
            if int(page.stem.split('-')[-1]) != index + 1:
                raise ValueError(f'{path.name} 渲染页码不连续')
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
            check_text(file, count)
        print(f'{file.name} 通过，共 {count} 页')
