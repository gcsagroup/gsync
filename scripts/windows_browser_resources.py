# Windows 客户端内嵌三个独立的开发扩展包；运行时无需 Python、网络下载或共享浏览器配置。
import base64
import hashlib
import json
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
WINDOWS = ROOT / 'extensions/windows-bookmarks'
SHARED = ROOT / 'extensions/browser'


def write_browser_resources(output: Path) -> list[Path]:
    """每个浏览器拥有独立的扩展身份、原生宿主及包，书签合并和加密协议共用现有实现。"""
    identities = json.loads((WINDOWS / 'identities.json').read_text(encoding='utf-8'))
    files = {name: (WINDOWS / name).read_text(encoding='utf-8') for name in
             ('background.mjs', 'connection.mjs', 'credentials.mjs', 'popup.html', 'popup.mjs')}
    # 内置包和独立扩展使用同一份浏览器根目录身份与树转换逻辑。
    for name in ('bookmarks.mjs', 'bookmark-tree.mjs', 'policy.mjs', 'crypto.mjs', 'style.css',
                 'remote-vault.mjs', 'remote-lookup.mjs', 'remote-bookmarks.mjs', 'vault-wire.mjs'):
        files[name] = (SHARED / name).read_text(encoding='utf-8')
    files['LICENSE.txt'] = (ROOT / 'LICENSE').read_text(encoding='utf-8')
    # 平铺包内的 PNG 以 Base64 保存，安装向导还原原始字节。
    icons = {str(size): f'gsync-{size}.png' for size in (16, 32, 48, 128)}
    for name in icons.values():
        files[name] = base64.b64encode((SHARED / 'icons' / name).read_bytes()).decode('ascii')
    result = []
    for browser, title in [('edge', 'Edge'), ('chrome', 'Chrome'), ('firefox', 'Firefox')]:
        manifest = {'manifest_version': 3, 'version': '2.0.0', 'name': f'Gsync 保险库 · {title}',
                    'description': '通过本机配对或连接服务器读写收藏夹与网站凭据。',
                    'permissions': ['bookmarks', 'storage', 'alarms', 'nativeMessaging','activeTab','scripting'],
                    'optional_host_permissions':['https://*/*','http://*/*'],
                    'icons': icons, 'action': {'default_popup': 'popup.html', 'default_title': 'Gsync 保险库', 'default_icon': icons}}
        if browser == 'firefox':
            identity = 'pbsync-firefox-bookmarks@gcsa.local'
            manifest['browser_specific_settings'] = {'gecko': {'id': identity, 'strict_min_version': '142.0',
                                                               'data_collection_permissions': {'required': ['none']}}}
            manifest['background'] = {'scripts': ['background.mjs'], 'type': 'module'}
        else:
            key = identities[browser]
            digest = hashlib.sha256(base64.b64decode(key, validate=True)).hexdigest()[:32]
            identity = 'chrome-extension://' + ''.join(chr(97 + int(c, 16)) for c in digest) + '/'
            manifest['key'] = key
            manifest['background'] = {'service_worker': 'background.mjs', 'type': 'module'}
        package = {**files, 'manifest.json': json.dumps(manifest, ensure_ascii=False, indent=2),
                   'target.mjs': f'// 由构建生成，宿主只接收本浏览器的请求。\nexport default "{browser}";\n'}
        artifact = output / f'browser-{browser}.json'
        artifact.write_text(json.dumps({'identity': identity, 'files': package}, ensure_ascii=False), encoding='utf-8')
        result.append(artifact)
    return result
