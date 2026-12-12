"""使用本机完整的 JDK 构建 Android 调试包。构建设置仅在子进程生效，版本记录与 APK 对应。"""
import argparse
import os
from pathlib import Path
import re
import shutil
import subprocess

from build import BUILD, ROOT, bump


def select_jdk():
    """只考虑可编译、可生成 Android 系统镜像的 JDK。IDE 只带运行时的安装不参与排序。"""
    homes = set()
    if os.environ.get("JAVA_HOME"):
        homes.add(Path(os.environ["JAVA_HOME"]))
    javac = shutil.which("javac")
    if javac:
        homes.add(Path(javac).resolve().parents[1])
    if os.name == "nt":
        programs = Path(os.environ.get("ProgramFiles", "C:/Program Files"))
        local = Path(os.environ.get("LOCALAPPDATA", Path.home() / "AppData/Local"))
        for parent in (programs / "Java", programs / "Microsoft", programs / "Eclipse Adoptium", Path.home() / ".jdks"):
            homes.update(parent.glob("*"))
        for parent in (local / "Programs", programs / "Android", programs / "JetBrains"):
            homes.update(parent.glob("*/jbr"))
    else:
        homes.update(Path("/usr/lib/jvm").glob("*"))
        for base in (Path("/Library"), Path.home() / "Library"):
            homes.update((base / "Java/JavaVirtualMachines").glob("*/Contents/Home"))
        homes.update(Path("/Applications").glob("Android Studio*.app/Contents/jbr/Contents/Home"))
    candidates = []
    suffix = ".exe" if os.name == "nt" else ""
    for home in homes:
        if not all((home / "bin" / (name + suffix)).is_file() for name in ("java", "javac", "jlink")):
            continue
        release = home / "release"
        if release.is_file():
            found = re.search(r'^JAVA_VERSION="(\d+(?:\.\d+)*)', release.read_text(encoding="utf-8"), re.M)
            if found:
                candidates.append((tuple(map(int, found[1].split("."))), home))
    if not candidates:
        raise SystemExit("缺少包含 java、javac 和 jlink 的本机 JDK。")
    return max(candidates)[1]


def build_android(offline):
    """使用工程 Wrapper 和固定 NDK、SDK 编译四种 ABI，并记录实际使用的 JDK、CMake 和 Ninja。"""
    project = ROOT / "apps/Portable"
    jdk = select_jdk()
    env = {**os.environ, "JAVA_HOME": str(jdk)}
    if os.name == "nt":
        vs = Path(env.get("ProgramFiles", "C:/Program Files")) / "Microsoft Visual Studio"
        ninja = sorted(vs.glob("*/*/Common7/IDE/CommonExtensions/Microsoft/CMake/Ninja"))
        paths = [jdk / "bin", *[p for p in (Path("C:/programs/cmake/bin"), *ninja) if p.is_dir()]]
        env["PATH"] = os.pathsep.join([*map(str, paths), env.get("PATH", "")])
    _, number = bump("android-debug")
    output = BUILD / "portable"
    output.mkdir(parents=True, exist_ok=True)
    log = output / f"android-build-{number}.log"
    wrapper = project / ("gradlew.bat" if os.name == "nt" else "gradlew")
    command = [str(wrapper), "--no-daemon", *(["--offline"] if offline else []),
               ":android:reportVaultToolchain", ":android:assembleDebug", ":android:testDebugUnitTest", ":android:assembleDebugAndroidTest"]
    with log.open("wb") as stream:
        stream.write(f"JAVA_HOME={jdk}\n".encode())
        stream.flush()
        subprocess.run([str(jdk / "bin/java"), "-version"], env=env, stdout=stream, stderr=stream, check=True)
        status = subprocess.run(command, cwd=project, env=env, stdout=stream, stderr=stream)
    if status.returncode:
        raise SystemExit(f"Android 构建失败，请查看 {log}")
    # 读取 AGP 为本次项目配置的真实可执行文件路径，不以 PATH 中的首个同名程序作为证明。
    cache = max((project / "android/.cxx/Debug").glob("*/*/CMakeCache.txt"), key=lambda f: f.stat().st_mtime_ns)
    entries = cache.read_text(encoding="utf-8")
    with log.open("ab") as stream:
        for match in ("CMAKE_COMMAND:INTERNAL", "CMAKE_MAKE_PROGRAM:FILEPATH", "CMAKE_CXX_COMPILER:[A-Z]+"):
            path = re.search(r"^" + match + r"=(.+)$", entries, re.M)
            if path:
                subprocess.run([path[1].strip(), "--version"], stdout=stream, stderr=stream, check=True)
    print(f"Android 构建 {number}，{log}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--offline", action="store_true", help="使用本机已有的依赖")
    build_android(parser.parse_args().offline)
