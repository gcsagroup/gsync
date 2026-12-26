#!/usr/bin/env python3
"""由同一套 24 格线稿重建 Android 和 iOS 的操作图标。仅更新资源时需要 fonttools 4.69.1 和 skia-pathops 0.9.2。"""
import argparse
import io
from pathlib import Path
from xml.etree import ElementTree

import pathops
from fontTools.fontBuilder import FontBuilder
from fontTools.pens.cu2quPen import Cu2QuPen
from fontTools.pens.transformPen import TransformPen
from fontTools.pens.ttGlyphPen import TTGlyphPen
from fontTools.svgLib.path import parse_path

ROOT = Path(__file__).resolve().parents[1]
OUTPUT = ROOT / 'assets/mobile/PBsyncActions.ttf'
SCALE = 50
EM = 24 * SCALE
STROKE = 1.8
FAMILY = 'PBsyncActions'

# 沿用客户端现有私用区码位，图形只包含轮廓。颜色、点击热区及读屏文案均由调用端提供。
CLOUD = 'M7 19a4.8 4.8 0 0 1-1-9.5 6.3 6.3 0 0 1 12.3.6A4.5 4.5 0 0 1 18 19'
ICONS = {
    0xe5cb: ('back', 'M15 5.5 8.5 12 15 18.5'),
    0xe5cc: ('forward', 'M9 5.5 15.5 12 9 18.5'),
    0xe5cf: ('down', 'M5.5 9 12 15.5 18.5 9'),
    0xe5d8: ('up', 'M12 20V4 M5 11l7-7 7 7'),
    0xe5db: ('moveDown', 'M12 4v16 M5 13l7 7 7-7'),
    0xe5cd: ('close', 'M5.5 5.5l13 13 M18.5 5.5l-13 13'),
    0xe5d4: ('more', 'M4.5 12h1 M11.5 12h1 M18.5 12h1'),
    0xe145: ('add', 'M12 4v16 M4 12h16'),
    0xe2c4: ('download', 'M12 3v12 M6.5 10l5.5 5.5 5.5-5.5 M3.5 16v2.5q0 2 2 2h13q2 0 2-2V16'),
    0xe872: ('trash', 'M3 6h18 M9 6V4q0-1 1-1h4q1 0 1 1v2 M5.5 6l.9 13q.1 2 2.1 2h7q2 0 2.1-2l.9-13 M10 10v7 M14 10v7'),
    0xe226: ('attach', 'M20 11.5l-8 8a5.6 5.6 0 0 1-8-8l8-8a3.7 3.7 0 0 1 5.3 5.3l-8 8a1.8 1.8 0 0 1-2.6-2.6l7.6-7.6'),
    0xe14d: ('copy', 'M14 4H5q-2 0-2 2v9 M10 8h9q2 0 2 2v9q0 2-2 2h-9q-2 0-2-2v-9q0-2 2-2Z'),
    0xe3c9: ('edit', 'M3 21l1-5L16.5 3.5q1.5-1.5 3 0l1 1q1.5 1.5 0 3L8 20Z M14 6l4 4'),
    0xe89e: ('open', 'M10 4H5q-2 0-2 2v13q0 2 2 2h13q2 0 2-2v-5 M14 3h7v7 M21 3 10 14'),
    0xe8b6: ('search', 'M17.5 10.5a7 7 0 1 1-14 0 7 7 0 1 1 14 0Z M15.5 15.5 21 21'),
    0xe897: ('lock', 'M7.5 10V7a4.5 4.5 0 0 1 9 0v3 M6.5 10h11q2.5 0 2.5 2.5v6q0 2.5-2.5 2.5h-11Q4 21 4 18.5v-6Q4 10 6.5 10Z M12 14v3'),
    0xe8f4: ('eye', 'M2 12Q6 5 12 5t10 7q-4 7-10 7T2 12Z M15 12a3 3 0 1 1-6 0 3 3 0 1 1 6 0Z'),
    0xe8f5: ('eyeOff', 'M3 3l18 18 M6.5 6.5Q4 8.5 2 12q5.5 9.5 14.5 6 M11 5q6-1 11 7l-2.3 3.1 M10 10a3 3 0 0 0 4 4'),
    0xe2c7: ('folder', 'M4.5 4h5l2.5 3h7.5Q22 7 22 9.5v8Q22 20 19.5 20h-15Q2 20 2 17.5v-11Q2 4 4.5 4Z'),
    0xe2cc: ('folderAdd', 'M12 20H4.5Q2 20 2 17.5v-11Q2 4 4.5 4h5l2.5 3h7.5Q22 7 22 9.5V12 M18 13v8 M14 17h8'),
    0xe894: ('site', 'M21 12a9 9 0 1 1-18 0 9 9 0 1 1 18 0Z M3 12h18 M12 3C6 7 6 17 12 21 18 17 18 7 12 3Z'),
    0xe853: ('account', 'M16 7a4 4 0 1 1-8 0 4 4 0 1 1 8 0Z M4 21v-1Q4 15 12 15t8 5v1'),
    0xe873: ('file', 'M6 3h8l6 6v10q0 2-2 2H6q-2 0-2-2V5q0-2 2-2Z M14 3v6h6 M8 13h8 M8 17h5'),
    0xe2c2: ('cloud', CLOUD + 'H7Z'),
    0xe2c3: ('backup', CLOUD + ' M12 21V10 M8 14l4-4 4 4'),
    0xe5d5: ('reload', 'M21 4v6h-6 M20.7 9A9 9 0 1 0 21 15'),
    0xe8b3: ('restore', 'M3 4v6h6 M3.3 9a9 9 0 1 1-.1 6 M12 7.5V12l3.5 2.5'),
    0xe0da: ('key', 'M13.5 10.5a5.7 5.7 0 1 0-3 3L13 16h3v3h2v2h3v-4Z M7.3 7.3h.5'),
    0xe90d: ('biometric', 'M4 6Q12-1 20 6 M2.5 12C4 3 20 3 21.5 12 M5 18C7 15 4 9 12 9q5.5 0 6 5l1 4 M8 20l1.5-6q.5-2 2.5-2t2.4 2l1.6 6 M12 15v6'),
    0xe8b8: ('settings', 'M3 7h3 M11 7h10 M3 17h10 M18 17h3 M11 7a2.5 2.5 0 1 1-5 0 2.5 2.5 0 1 1 5 0Z M18 17a2.5 2.5 0 1 1-5 0 2.5 2.5 0 1 1 5 0Z'),
    0xe047: ('stop', 'M7 5h10q2 0 2 2v10q0 2-2 2H7q-2 0-2-2V7q0-2 2-2Z'),
    0xe869: ('tools', 'M14 4a5 5 0 0 0-4 6L3 17a2.8 2.8 0 0 0 4 4l7-7a6 6 0 0 0 7-7l-3.5 3.5-4-4L17 3a6 6 0 0 0-3 1Z'),
    0xe164: ('sort', 'M4 5h16 M4 12h11 M4 19h6'),
    0xe915: ('compare', 'M3 8h18l-5-5 M21 16H3l5 5'),
    0xe242: ('reading', 'M10 5h11 M10 12h11 M10 19h11 M3 5h2 M3 12h2 M3 19h2'),
}


# 底栏选中态与普通按钮用途不同。沿用已有 Android 矢量稿，iOS 无需再维护一份近似轮廓。
DRAWABLES = {
    0xf001: ('starTab', 'nav_star'), 0xf002: ('starSelected', 'nav_star_filled'),
    0xf003: ('keyTab', 'nav_key'), 0xf004: ('keySelected', 'nav_key_filled'),
    0xf005: ('syncTab', 'nav_sync'), 0xf006: ('syncSelected', 'nav_sync_filled'),
    0xf007: ('chatTab', 'nav_chat'), 0xf008: ('chatSelected', 'nav_chat_filled'),
    0xf009: ('dice', 'vault_dice'), 0xf00a: ('createVault', 'vault_add_outline'),
}


def outline(commands, scale=SCALE, stroke=STROKE):
    """先映射到统一字面框，扩展线稿的圆头描边。实心图标用奇偶填充保留镂空。"""
    path = pathops.Path()
    parse_path(commands, TransformPen(path.getPen(), (scale, 0, 0, -scale, 0, 1000)))
    if stroke:
        path.stroke(stroke * scale, pathops.LineCap.ROUND_CAP, pathops.LineJoin.ROUND_JOIN, 4)
        path.convertConicsToQuads()
    else:
        path.fillType = pathops.FillType.EVEN_ODD
    return path


def drawable(name):
    """只读取项目内指定的方形、无变换矢量文件。拒绝无法直接映射到字形的图层。"""
    root = ElementTree.parse(ROOT / f'apps/Portable/android/src/main/res/drawable/{name}.xml').getroot()
    android = '{http://schemas.android.com/apk/res/android}'
    if root.get(android + 'viewportWidth') != root.get(android + 'viewportHeight'):
        raise ValueError(f'图标必须为正方形 {name}')
    scale = EM / float(root.attrib[android + 'viewportWidth'])
    result = pathops.Path()
    for layer in root:
        if layer.tag != 'path':
            raise ValueError(f'不支持的图层 {name}')
        stroke = float(layer.get(android + 'strokeWidth', '0'))
        path = outline(layer.attrib[android + 'pathData'], scale, stroke)
        if not stroke:
            if len(root) != 1 or layer.get(android + 'fillType') != 'evenOdd':
                raise ValueError(f'不支持的填充方式 {name}')
            return path
        result.addPath(path)
    return result


def glyph(name, path):
    """合并相交线段，防止两端渲染时交点出现空洞。"""
    path = pathops.simplify(path, clockwise=True)
    left, bottom, right, top = path.bounds
    if not (0 <= left < right <= EM and -200 <= bottom < top <= 1000):
        raise ValueError(f'图标越过画布边界 {name}')
    pen = TTGlyphPen(None)
    path.draw(Cu2QuPen(pen, max_err=0.5))
    return pen.glyph(), (EM, round(left))


def build():
    """保持每个图标的正方形字面框，固定时间戳以便逐字节检查提交的字体。"""
    font = FontBuilder(EM, isTTF=True)
    shapes = {'.notdef': TTGlyphPen(None).glyph()}
    metrics = {'.notdef': (EM, 0)}
    catalog = {code: (name, outline(data)) for code, (name, data) in ICONS.items()}
    catalog.update({code: (name, drawable(file)) for code, (name, file) in DRAWABLES.items()})
    for name, path in catalog.values():
        shapes[name], metrics[name] = glyph(name, path)
    font.setupGlyphOrder(list(shapes))
    font.setupCharacterMap({code: name for code, (name, _) in catalog.items()})
    font.setupGlyf(shapes)
    font.setupHorizontalMetrics(metrics)
    font.setupHorizontalHeader(ascent=1000, descent=-200)
    font.setupNameTable({'familyName': FAMILY, 'styleName': 'Regular', 'uniqueFontIdentifier': FAMILY,
                         'fullName': FAMILY, 'psName': FAMILY})
    font.setupOS2(sTypoAscender=1000, sTypoDescender=-200, usWinAscent=1000, usWinDescent=200)
    font.setupPost()
    font.font.recalcTimestamp = False
    font.font['head'].created = font.font['head'].modified = 3786912000
    buffer = io.BytesIO()
    font.save(buffer)
    return buffer.getvalue()


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--check', action='store_true', help='仅校验已打包的图标是否与源线稿一致')
    args = parser.parse_args()
    data = build()
    if args.check:
        if OUTPUT.read_bytes() != data:
            raise SystemExit('请重新生成操作图标字体。')
    else:
        OUTPUT.parent.mkdir(exist_ok=True)
        OUTPUT.write_bytes(data)
