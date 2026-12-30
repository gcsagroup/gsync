"""仅在 Mac 构建机冻结连接器。依赖检查和构建失败时保留上一版程序及对应授权文本。"""
from importlib import metadata
from pathlib import Path
import shutil
import subprocess
import sys
import sysconfig
import tempfile

ROOT = Path(__file__).resolve().parents[1]


def _dependencies(folder):
    """收集两个锁文件中的固定版本，复制授权文件前一次核对所有安装。"""
    packages = {}
    for lock in ('requirements-lock.txt', 'requirements-build.txt'):
        for line in (folder / lock).read_text(encoding='utf-8').splitlines():
            line = line.strip()
            if not line or line.startswith(('#', '-r ')):
                continue
            name, version = line.split('==')
            if packages.setdefault(name, version) != version:
                raise SystemExit('连接器依赖版本冲突：' + name)
    checked = {}
    for name, version in packages.items():
        dist = metadata.distribution(name)
        if dist.version != version:
            raise SystemExit('请先安装锁定的连接器构建依赖：' + name)
        checked[name] = dist
    return checked


def _notices(packages, target):
    """只复制发行元数据目录内的声明，保留嵌套授权目录。"""
    target.mkdir()
    for name, dist in packages.items():
        for item in dist.files or ():
            _, marker, tail = item.as_posix().partition('.dist-info/')
            if not marker or not any(word in tail.lower() for word in ('license', 'notice', 'copying')):
                continue
            relative = Path(tail)
            if relative.anchor or '..' in relative.parts:
                raise ValueError('授权文件路径超出发行目录')
            dest = target / name / relative
            dest.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(dist.locate_file(item), dest)
    shutil.copyfile(Path(sysconfig.get_path('stdlib')) / 'LICENSE.txt', target / 'Python-LICENSE.txt')


def _publish(stage, out):
    """同卷替换生成物。旧声明移出临时目录保存，恢复失败时留给构建者核对。"""
    binary = stage / 'pbsync-connector'
    if not binary.is_file() or binary.is_symlink() or not binary.stat().st_size:
        raise SystemExit('连接器构建未生成有效文件')
    notices = out / 'ConnectorNotices'
    backup = out / '.previous-notices'
    if backup.exists() or backup.is_symlink() or notices.is_symlink():
        raise SystemExit('请先核对上次构建保留的授权目录')
    had_previous = notices.exists()
    if had_previous:
        if not notices.is_dir():
            raise SystemExit('授权目录类型错误')
        notices.rename(backup)
    try:
        (stage / notices.name).rename(notices)
        try:
            binary.replace(out / binary.name)
        except OSError:
            notices.rename(stage / notices.name)
            raise
    except OSError:
        if had_previous:
            backup.rename(notices)
        raise
    if had_previous:
        shutil.rmtree(backup)


def freeze(root):
    """只复用 PyInstaller 工作缓存，输出在独立目录生成，避免把旧文件当作本轮产物。"""
    folder = root / 'tools/connectors'
    packages = _dependencies(folder)
    out = root / 'build/mac-connector'
    out.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=out) as tmp:
        stage = Path(tmp)
        _notices(packages, stage / 'ConnectorNotices')
        subprocess.run([sys.executable, '-m', 'PyInstaller', '--noconfirm', '--onefile', '--name', 'pbsync-connector',
                        '--distpath', stage, '--specpath', out, '--workpath', out / 'work',
                        '--collect-all', 'pykeepass', '--copy-metadata', 'pykeepass',
                        '--hidden-import', '_cffi_backend', folder / 'connector.py'], check=True)
        _publish(stage, out)


if __name__ == '__main__':
    freeze(ROOT)
