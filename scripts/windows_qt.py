"""构建完整的 Windows Qt Fluent 应用目录。两个入口共享一套 Qt DLL、样式和平台插件。"""
import os
import re
import sys
import tempfile
from pathlib import Path
import shutil
import subprocess

from build import BUILD, ROOT, bump
from windows_sqlcipher import build_sqlcipher


def _same_file(left: Path, right: Path) -> bool:
    """部署工具会保留修改时间。同名同大小的 DLL 仍须逐块核对，不能复用上次发布的比较缓存。"""
    if left.stat().st_size != right.stat().st_size:
        return False
    with left.open('rb') as source, right.open('rb') as target:
        while True:
            block = source.read(256 * 1024)
            if block != target.read(256 * 1024):
                return False
            if not block:
                return True


def _same_runtime(staged: Path, package: Path) -> bool:
    """只有两个入口以外的文件清单和内容完全相同时，才允许在原目录更新。"""
    def files(folder: Path) -> set[Path]:
        return {path.relative_to(folder) for path in folder.rglob("*") if path.is_file()}

    entries = files(staged)
    binaries = {Path("Gsync.exe"), Path("Gsync-Server.exe")}
    if not binaries <= entries or entries != files(package):
        return False
    return all(_same_file(staged / name, package / name) for name in entries - binaries)


def _replace_executables(staged: Path, package: Path) -> None:
    """逐个替换两个程序。第二个入口被占用时恢复第一个，不能混用两个构建号。"""
    client = package / "Gsync.exe"
    service = package / "Gsync-Server.exe"
    # 仅在同卷的本次临时目录暂存一份客户端，不要求目标卷支持硬链接，不能先删除旧入口。
    backup = staged / "client.rollback"
    shutil.copy2(client, backup)
    (staged / client.name).replace(client)
    try:
        (staged / service.name).replace(service)
    except OSError:
        backup.replace(client)
        raise


def publish_qt(staged: Path, package: Path) -> None:
    """只发布到固定 app 目录。保留一个仅供替换失败时回滚的槽位，不按构建号归档。"""
    rollback = package.with_name(".app-rollback")
    root = package.parent.resolve()
    if package.resolve() != root / "app" or rollback.resolve() != root / ".app-rollback":
        raise ValueError("Qt 发布和回滚目录必须是构建目录内的固定目录，不能是链接")
    # 在清理旧槽位前排除路径重叠，避免误删本轮暂存包或把当前应用移动到自身内部。
    source = staged.resolve()
    for protected in (root / "app", root / ".app-rollback"):
        if source == protected or source in protected.parents or protected in source.parents:
            raise ValueError("暂存包不能和应用或回滚目录重叠")
    if staged.is_symlink() or (staged.exists() and not staged.is_dir()):
        raise ValueError("暂存包必须是独立目录")
    # 回滚目录留在临时目录之外，避免替换失败且还原受阻时丢失唯一的可用版本。
    if rollback.exists():
        if not package.exists():
            rollback.rename(package)
        else:
            # 上次已发布成功，但旧程序尚未释放 DLL。只重试清理固定槽位，不扫描版本号或用户目录。
            shutil.rmtree(rollback)
    if not package.exists():
        staged.rename(package)
        return
    try:
        package.rename(rollback)
    except PermissionError:
        # Windows 可能只占用了目录句柄。运行库有任何变化时仍须整包更新，避免混用 Qt 插件。
        if not _same_runtime(staged, package):
            raise
        _replace_executables(staged, package)
        return
    try:
        staged.rename(package)
    except OSError:
        rollback.rename(package)
        raise
    try:
        shutil.rmtree(rollback)
    except PermissionError:
        print(f"之前的运行目录仍在使用：{rollback}", file=sys.stderr)


def build_qt(native, with_tests):
    """显式选择与 Qt 匹配的 MinGW，复用既有的加密库校验、扩展打包与版本资源。"""
    sdk = Path(os.environ.get("PBSYNC_QT", ""))
    if os.environ.get("PBSYNC_QT") and not (sdk / "bin/windeployqt.exe").is_file():
        raise SystemExit("PBSYNC_QT 指定的目录中缺少 windeployqt.exe")
    if not (sdk / "bin/windeployqt.exe").is_file():
        kits = [p.parent.parent for p in Path("C:/Qt").glob("6.*/mingw_64/bin/windeployqt.exe")]
        if not kits:
            raise SystemExit("请用 PBSYNC_QT 指定 Qt 6.8 或更高版本的 mingw_64 目录")
        sdk = max(kits, key=lambda p: tuple(int(x) for x in p.parent.name.split(".")))
    tools = sdk.parent.parent / "Tools"
    # SQLCipher、Qt 和应用必须使用匹配的 MinGW ABI，不能随 PATH 切到另一套 CRT。
    config = (sdk / "mkspecs/qconfig.pri").read_text(encoding="utf-8")
    parts = [re.search(rf"^QT_GCC_{field}_VERSION\s*=\s*(\d+)", config, re.M)
             for field in ("MAJOR", "MINOR", "PATCH")]
    if not all(parts):
        raise SystemExit("该 Qt 套件未声明 MinGW 编译器版本")
    version_parts = [part.group(1) for part in parts]
    kit_bin = tools / ("mingw" + "".join(version_parts) + "_64") / "bin"
    gcc = Path(os.environ.get("PBSYNC_MINGW_BIN", kit_bin)) / "x86_64-w64-mingw32-gcc.exe"
    if not gcc.is_file() or subprocess.check_output([gcc, "-dumpfullversion"], text=True).strip() != ".".join(version_parts):
        raise SystemExit("请用 PBSYNC_MINGW_BIN 指定与所选 Qt 套件匹配的 MinGW bin 目录")
    os.environ["PATH"] = os.pathsep.join([str(sdk / "bin"), str(gcc.parent), os.environ["PATH"]])
    cmake = shutil.which("cmake") or str(tools / "CMake_64/bin/cmake.exe")
    ninja = shutil.which("ninja") or str(tools / "Ninja/ninja.exe")
    os.environ["PATH"] = os.pathsep.join([str(Path(ninja).parent), str(Path(cmake).parent), os.environ["PATH"]])
    target = BUILD / "windows-qt"
    work = target / "cmake"
    binaries = work / "bin"
    package = target / "app"
    target.mkdir(parents=True, exist_ok=True)
    work.mkdir(exist_ok=True)
    source = ROOT / "apps/Windows/qt"
    version, number = bump("windows-qt")
    for name, description in (("Gsync", "Gsync Windows"), ("Gsync-Server", "Gsync 同步服务")):
        native.write_resource(name + ".exe", description, version, number, target)
    include, libs = build_sqlcipher(target, str(gcc), target / "sqlcipher.log")
    subprocess.run([cmake, "--fresh", "-S", source, "-B", work, "-G", "Ninja", "-DCMAKE_BUILD_TYPE=Release",
                    f"-DCMAKE_MAKE_PROGRAM={Path(ninja).as_posix()}", f"-DCMAKE_PREFIX_PATH={sdk.as_posix()}",
                    f"-DCMAKE_C_COMPILER={gcc.as_posix()}", f"-DCMAKE_CXX_COMPILER={(gcc.parent / 'g++.exe').as_posix()}",
                    f"-DSQL_INCLUDE={include.as_posix()}", f"-DSQL_OBJECT={Path(libs[0]).as_posix()}",
                    f"-DCRYPTO_LIBRARY={Path(libs[1]).as_posix()}", f"-DRESOURCE_DIR={target.as_posix()}",
                    f"-DPACKAGE_DIR={binaries.as_posix()}", "-DPBSYNC_QT_TESTS=" + ("ON" if with_tests else "OFF")], check=True)
    subprocess.run([cmake, "--build", work, "--parallel", "4"], check=True)
    # 在同一卷的临时目录中组装和验证整套 DLL，成功后一起替换，避免混用前一版插件。
    with tempfile.TemporaryDirectory(prefix="fluent-", dir=target) as tmp:
        staged = Path(tmp) / "app"
        staged.mkdir()
        for filename in ("Gsync.exe", "Gsync-Server.exe", "qt.conf"):
            shutil.copy2(binaries / filename, staged / filename)
        subprocess.run([sdk / "bin/windeployqt.exe", "--release", "--qmldir", source / "qml",
                        "--dir", staged, staged / "Gsync.exe", staged / "Gsync-Server.exe"], check=True)
        if with_tests:
            subprocess.run([sys.executable, ROOT / "apps/Windows/tests/qt_windows_check.py", staged,
                            "--runner", work / "QtWindowsCheck.exe", "--previews", target / "previews"], check=True)
        publish_qt(staged, package)
    print(f"Gsync Qt {version}.{number}  {package}")
