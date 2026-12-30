"""为一次 Apple 构建选择本机最新且含目标 SDK 的 Xcode。设置只作用于当前构建进程。"""
import os
from pathlib import Path
import re
import subprocess


def _probe(command, developer=None):
    """单个损坏的安装不能卡住所有构建。探测时仅给子进程设置开发目录。"""
    env = None if developer is None else {**os.environ, "DEVELOPER_DIR": str(developer)}
    try:
        result = subprocess.run(command, env=env, capture_output=True, text=True, timeout=30)
    except (OSError, subprocess.TimeoutExpired, UnicodeError):
        return ""
    return result.stdout.strip() if result.returncode == 0 else ""


def _installations():
    return {app / "Contents/Developer" for base in (Path("/Applications"), Path.home() / "Applications")
            for app in base.glob("Xcode*.app")}


def select_xcode(sdk):
    """按版本从新到旧查找可用 SDK。同版本优先显式配置，其次为系统选中的开发目录。"""
    candidates = _installations()
    active = _probe(["/usr/bin/xcode-select", "-p"])
    selected = Path(active) if active else None
    configured = None
    if selected:
        candidates.add(selected)
    if os.environ.get("DEVELOPER_DIR"):
        configured = Path(os.environ["DEVELOPER_DIR"]).absolute()
        if configured.suffix == ".app":
            configured = configured / "Contents/Developer"
        candidates.add(configured)
    versions = []
    for path in sorted(candidates):
        if not (path / "usr/bin/xcodebuild").is_file():
            continue
        version = _probe(["/usr/bin/xcodebuild", "-version"], path)
        match = re.match(r"Xcode (\d+(?:\.\d+)*)(?=\s|$)", version)
        if match:
            rank = (tuple(map(int, match[1].split("."))), path == configured, path == selected)
            versions.append((rank, path, version))
    # 已找到可用的最高版本时停止，避免对其余安装逐一启动 xcrun。
    for _, path, version in sorted(versions, key=lambda entry: entry[0], reverse=True):
        sdk_version = _probe(["/usr/bin/xcrun", "--sdk", sdk, "--show-sdk-version"], path)
        if re.fullmatch(r"\d+(?:\.\d+)*", sdk_version):
            os.environ["DEVELOPER_DIR"] = str(path)
            return f"{path}\n{version}\n{sdk} {sdk_version}\n"
    raise SystemExit(f"本机没有可构建 {sdk} 的 Xcode")
