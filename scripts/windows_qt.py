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
    for name, description in (("PBsync", "PB Sync Windows"), ("PBsync-WebDAV", "PB Sync WebDAV")):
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
        for filename in ("PBsync.exe", "PBsync-WebDAV.exe", "qt.conf"):
            shutil.copy2(binaries / filename, staged / filename)
        subprocess.run([sdk / "bin/windeployqt.exe", "--release", "--qmldir", source / "qml",
                        "--dir", staged, staged / "PBsync.exe", staged / "PBsync-WebDAV.exe"], check=True)
        if with_tests:
            subprocess.run([sys.executable, ROOT / "apps/Windows/tests/qt_windows_check.py", staged,
                            "--runner", work / "QtWindowsCheck.exe", "--previews", target / "previews"], check=True)
        previous = target / ("previous-" + str(number))
        if package.exists():
            package.rename(previous)
        try:
            staged.rename(package)
        except OSError:
            if previous.exists():
                previous.rename(package)
            raise
        if previous.exists():
            try:
                shutil.rmtree(previous)
            except PermissionError:
                print(f"之前的运行目录仍在使用：{previous}", file=sys.stderr)
    print(f"PB Sync Qt {version}.{number}  {package}")
