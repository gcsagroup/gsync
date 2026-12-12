"""在真实 Windows WebDAV 服务上测量一万、十万条目的加密保险库。临时服务与测试数据随上下文关闭。"""
import argparse
from pathlib import Path
import socket
import subprocess
import tempfile
from webdav_vault_check import serve


def measure(node, executable):
    for count in (10000, 100000):
        with tempfile.TemporaryDirectory(prefix="pbsync-scale-") as directory:
            with socket.socket() as reserved:
                reserved.bind(("127.0.0.1", 0))
                port = reserved.getsockname()[1]
            with serve(executable, directory, port):
                subprocess.run([node, Path(__file__).with_suffix(".mjs"), directory,
                                f"http://127.0.0.1:{port}/dav/", str(count)], check=True, timeout=1800)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--node", type=Path, required=True)
    parser.add_argument("--service", type=Path, default=Path("build/windows/PBsync-WebDAV.exe"))
    args = parser.parse_args()
    measure(args.node, args.service.resolve())
