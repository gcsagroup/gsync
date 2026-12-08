"""为一次 Apple 构建选择本机最新且含目标 SDK 的 Xcode。设置只作用于当前构建进程。"""
import os
from pathlib import Path
import re
import subprocess


def select_xcode(sdk):
    """检查当前开发目录和标准应用目录，以 Xcode 实际版本和 SDK 可用性决定工具链。"""
    candidates = {app / "Contents/Developer" for base in (Path("/Applications"), Path.home() / "Applications")
                  for app in base.glob("Xcode*.app")}
    selected = subprocess.run(["/usr/bin/xcode-select", "-p"], capture_output=True, text=True)
    if selected.returncode == 0:
        candidates.add(Path(selected.stdout.strip()))
    if os.environ.get("DEVELOPER_DIR"):
        configured = Path(os.environ["DEVELOPER_DIR"])
        candidates.add(configured / "Contents/Developer" if configured.suffix == ".app" else configured)
    compatible = []
    for path in sorted(candidates):
        if not (path / "usr/bin/xcodebuild").is_file():
            continue
        env = {**os.environ, "DEVELOPER_DIR": str(path)}
        version = subprocess.run(["/usr/bin/xcodebuild", "-version"], env=env, text=True, capture_output=True)
        match = re.search(r"^Xcode (\d+(?:\.\d+)*)", version.stdout)
        sdk_version = subprocess.run(["/usr/bin/xcrun", "--sdk", sdk, "--show-sdk-version"],
                                     env=env, text=True, capture_output=True)
        if version.returncode == sdk_version.returncode == 0 and match:
            compatible.append((tuple(map(int, match[1].split("."))), path,
                               version.stdout.strip() + "\n" + sdk + " " + sdk_version.stdout.strip()))
    if not compatible:
        raise SystemExit(f"本机没有可构建 {sdk} 的 Xcode")
    _, path, label = max(compatible, key=lambda candidate: candidate[0])
    os.environ["DEVELOPER_DIR"] = str(path)
    return f"{path}\n{label}\n"
