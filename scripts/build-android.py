"""使用本机完整的 JDK 构建 Android 调试包。构建设置仅在子进程生效，版本记录与 APK 对应。"""
import argparse
import os
from pathlib import Path
import re
import shutil
import subprocess

from build import BUILD, ROOT, bump


def _jdk_candidates():
    """从环境和平台默认安装位置收集候选，不改变用户的 JAVA_HOME。"""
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
    return homes


def select_jdk():
    """应用与共享库均要求 Java 17。优先最新完整安装，同版本优先已配置的 JAVA_HOME。"""
    preferred = os.environ.get("JAVA_HOME")
    preferred = Path(preferred).absolute() if preferred else None
    suffix = ".exe" if os.name == "nt" else ""
    candidates = []
    # Wrapper 的工作目录与启动脚本的目录不同，必须先固定相对路径的含义。
    for home in {path.absolute() for path in _jdk_candidates()}:
        if not all((home / "bin" / (name + suffix)).is_file() for name in ("java", "javac", "jlink")):
            continue
        try:
            release = (home / "release").read_text(encoding="utf-8")
        except (OSError, UnicodeError):
            # 残留安装或损坏的版本文件不能阻止使用其他可用的工具链。
            continue
        found = re.search(r'^JAVA_VERSION="(\d+(?:\.\d+)*)(?:[-+][^"\r\n]+)?"[ \t]*$', release, re.M)
        if not found:
            continue
        version = tuple(map(int, found[1].split(".")))
        if version[0] >= 17:
            candidates.append((version, home == preferred, home))
    if not candidates:
        raise SystemExit("缺少包含 java、javac 和 jlink 的本机 JDK 17 或更高版本。")
    return max(candidates)[2]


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
