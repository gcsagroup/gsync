"""仅监听回环地址的网页样本，记录真实请求并发。"""
import argparse
import json
import struct
import zlib
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from urllib.parse import urlsplit

guard = threading.Lock()
active = peak = 0
def png_chunk(kind, data):
    return struct.pack('>I', len(data)) + kind + data + struct.pack('>I', zlib.crc32(kind + data))


# 两种颜色的真实 PNG，以便从导出的 PDF 中检查是否画出了图片。
row = bytes([0]) + bytes.fromhex('15bca4') * 24 + bytes.fromhex('ff763b') * 24
picture = (bytes.fromhex('89504e470d0a1a0a') + png_chunk(b'IHDR', struct.pack('>2I5B', 48, 32, 8, 2, 0, 0, 0))
           + png_chunk(b'IDAT', zlib.compress(row * 32)) + png_chunk(b'IEND', b''))
page = ('<!doctype html><html><head><meta charset=utf-8><title>测试文章</title>'
        '<link rel="stylesheet" href="/theme"></head><body><article>'
        '<h2>海上日记</h2><p>First &amp; second 中文正文。</p>'
        '<img alt="双色插图" width="96" height="64" src="/static/picture.png">'
        '<table><thead><tr><th>城市</th><th>潮位</th></tr></thead>'
        '<tbody><tr><td>上海</td><td>高 | 低</td></tr></tbody></table>'
        '<pre><code class="language-python">def tide():\n    return 3</code></pre>'
        '<div class="example_code"><div class="hl-main"><span>&lt;section&gt;</span><br>'
        '<span>  示例</span><br><span>&lt;/section&gt;</span></div></div>'
        '<p><a href="/more">延伸阅读</a> <a href="javascript:doEvil()">不可执行的链接</a></p>'
        '<p>日月山水 · ⽇⽉⼭⽔ · 𠮷野</p>'
        '<p>跨样式 <strong>保留</strong> 原文</p><span style="display:none">隐藏选区标记</span>'
        '<script>hiddenSecret()</script><style>.hiddenStyle{}</style>'
        '<p>&lt;script&gt;仅为文字&lt;/script&gt;</p><ul><li>第一项</li></ul>'
        + '<p>换页测试 · Offline page content.</p>' * 85 + '<p>最后一行 END</p></article></body></html>').encode()


class Handler(BaseHTTPRequestHandler):
    def log_message(self, *_):
        pass

    def do_HEAD(self):
        self.respond(False)

    def do_GET(self):
        self.respond(True)

    def respond(self, body):
        global active, peak
        path = urlsplit(self.path).path
        if path == '/stats':
            with guard:
                content = json.dumps(dict(peak=peak, active=active)).encode()
            self.reply(200, 'application/json', content, body)
            return
        with guard:
            active += 1
            peak = max(peak, active)
        try:
            if path == '/slow':
                time.sleep(17)
            elif path.startswith('/concurrent'):
                time.sleep(.22)
            if path in ('/redirect', '/theme'):
                self.send_response(302)
                self.send_header('Location', '/article' if path == '/redirect' else '/static/css/main.css')
                self.end_headers()
                return
            if path == '/head' and not body:
                self.reply(405, 'text/plain', b'', False)
            elif path[1:] in ('401', '403', '404', '410', '429', '500'):
                self.reply(int(path[1:]), 'text/html', b'error', body)
            elif path == '/static/css/main.css':
                self.reply(200, 'text/css', b'@import "palette.css"; h2{padding:12px;color:white;background:#3650a3}', body)
            elif path == '/static/css/palette.css':
                self.reply(200, 'text/css', b'table{background:#a4e8d4} th{background-image:url(../picture.png)}', body)
            elif path == '/static/picture.png':
                self.reply(200, 'image/png', picture, body)
            elif path == '/style-use':
                self.reply(200, 'text/html', b"""<link rel="stylesheet" href="/usage.css">
                    <link rel="stylesheet" media="(min-width:8000px)" href="/bad/unused-sheet">
                    <article><p class="used">Visible text</p><p hidden class="hidden">Hidden</p>
                    <table><tr><td background="/bad/active">Visible cell</td></tr>
                    <tr hidden><td background="/bad/hidden-legacy">Hidden cell</td></tr></table>
                    <img src="/bad/shared" alt="missing"><img src="/bad/shared#again" alt="repeated"></article>""", body)
            elif path == '/usage.css':
                self.reply(200, 'text/css', b"""@import "/bad/active-sheet"; @import "/bad/inactive-sheet" (min-width:8000px);
                    .absent{background:url(/bad/unused)} .used{background:url(/bad/overridden)}
                    .used{background:url(/bad/active),url(/bad/shared)} .hidden{background:url(/bad/hidden)}
                    .used::before{content:'x';background:url(/bad/pseudo)}
                    @media (min-width:8000px){.used{background:url(/bad/wide)}}
                    @media screen{.used::after{content:'s';background-image:url(/bad/screen-one)}}
                    @media print{.used::after{content:'p';background-image:url(/bad/print-one),url(/bad/print-two)}}
                    @font-face{font-family:Unused;src:url(/bad/unused-font)}
                    @font-face{font-family:Active;src:url(/bad/active-font)} .used{font-family:Active,serif}""", body)
            elif path.startswith('/bad/'):
                self.reply(404, 'text/plain', b'missing', body)
            elif path == '/resource-errors':
                self.reply(200, 'text/html; charset=utf-8', ('<article>资源错误对照'
                    '<img alt="插图𠮷野" src="/403"><img src="/403#again">'
                    '<img src="/410"><img src="/500"><img src="/static/css/main.css">'
                    '<img src="/empty-asset"></article>').encode(), body)
            elif path == '/empty-asset':
                self.reply(200, 'image/png', b'', body)
            elif path == '/missing-picture':
                self.reply(200, 'text/html', b'<article>ok<img src="/404" alt="missing"></article>', body)
            elif path == '/binary':
                self.reply(200, 'image/png', b'PNG', body)
            elif path == '/oversize':
                self.reply(200, 'text/plain', b'a' * (2 * 1024 * 1024 + 1), body)
            elif path == '/empty':
                self.reply(200, 'text/html', b'<body><script>noBody()</script>', body)
            elif path == '/plain':
                self.reply(200, 'text/plain; charset=utf-8', '独立纯文本\n最后一行 END'.encode(), body)
            else:
                self.reply(200, 'text/html; charset=utf-8', page, body)
        finally:
            with guard:
                active -= 1

    def reply(self, code, content_type, data, body):
        self.send_response(code)
        self.send_header('Content-Type', content_type)
        self.send_header('Content-Length', str(len(data)))
        self.end_headers()
        if body:
            try:
                self.wfile.write(data)
            except (BrokenPipeError, ConnectionResetError):
                pass


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--port', type=int, default=0)
    args = parser.parse_args()
    server = ThreadingHTTPServer(('127.0.0.1', args.port), Handler)
    print(server.server_port, flush=True)
    server.serve_forever()
