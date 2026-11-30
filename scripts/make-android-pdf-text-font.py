#!/usr/bin/env python3
"""重建 Android PDF 选区字体模板。仅重建资源时需要 fontTools。"""
from pathlib import Path

from fontTools.fontBuilder import FontBuilder
from fontTools.pens.ttGlyphPen import TTGlyphPen

output = Path(__file__).resolve().parents[1] / 'apps/Portable/android/src/main/res/raw/pdf_text_font.ttf'
font = FontBuilder(1000, isTTF=True)
names = ['.notdef'] + [f'g{i}' for i in range(256)]
font.setupGlyphOrder(names)
# 以非 BMP 的起点生成 format 12；运行时每组只平移这一段 Unicode 映射。
font.setupCharacterMap({0x10000 + i: names[i + 1] for i in range(256)})
font.font['cmap'].tables = [t for t in font.font['cmap'].tables if t.format == 12]
pen = TTGlyphPen(None)
pen.moveTo((0, -200))
pen.lineTo((0, 800))
pen.lineTo((1000, 800))
pen.lineTo((1000, -200))
pen.closePath()
# 不同字符保有独立的字形编号。矩形给阅读器提供选区，被原网页画面完全覆盖。
glyph = pen.glyph()
font.setupGlyf({name: glyph for name in names})
font.setupHorizontalMetrics({name: (1000, 0) for name in names})
font.setupHorizontalHeader(ascent=800, descent=-200)
font.setupNameTable({'familyName': 'PBsync PDF Selection', 'styleName': 'Regular',
                     'uniqueFontIdentifier': 'PBsync-PDF-Selection', 'fullName': 'PBsync PDF Selection',
                     'psName': 'PBsync-PDF-Selection'})
font.setupOS2(sTypoAscender=800, sTypoDescender=-200, usWinAscent=800, usWinDescent=200)
font.setupPost(keepGlyphNames=False)
font.font.recalcTimestamp = False
font.font['head'].created = font.font['head'].modified = 3786912000
font.save(output)
