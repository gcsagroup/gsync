"""用真实 HTTP.sys 服务验证统一保险库发布与回读。只使用回环端口和临时合成密文。"""
import argparse
import base64
from concurrent.futures import ThreadPoolExecutor
from contextlib import contextmanager
import hashlib
import http.client
import json
from pathlib import Path
import socket
import subprocess
import tempfile
import time


AUTH = "Basic " + base64.b64encode(b"fixture:fixture-only").decode()
MANIFEST = "manifest.pbv"


def request(port, method, name, data=None, **conditions):
    """保留响应标签供下一次条件更新；每次请求独立建立连接。"""
    conn = http.client.HTTPConnection("127.0.0.1", port, timeout=5)
    try:
        conn.request(method, "/dav/" + name, data, {"Authorization": AUTH, **conditions})
        response = conn.getresponse()
        return response.status, response.getheader("ETag"), response.read()
    finally:
        conn.close()


@contextmanager
def serve(executable, folder, port):
    """使用匿名管道控制本次服务生命周期。已运行的独立实例不会被测试停止。"""
    config = dict(port=port, root=str(folder), user="fixture", password="fixture-only", mode=0)
    with subprocess.Popen([executable, "--fixture"], stdin=subprocess.PIPE,
                          creationflags=subprocess.CREATE_NO_WINDOW) as child:
        try:
            child.stdin.write(base64.b64encode(json.dumps(config).encode()) + b"\n")
            child.stdin.flush()
            deadline = time.monotonic() + 8
            while time.monotonic() < deadline:
                if child.poll() is not None:
                    raise RuntimeError(f"服务启动失败（退出码 {child.returncode}）")
                try:
                    if request(port, "GET", MANIFEST)[0] in (200, 404):
                        break
                except OSError:
                    pass
                time.sleep(0.05)
            else:
                raise TimeoutError("服务未就绪")
            yield
        finally:
            child.stdin.close()
            child.wait(8)


def verify(executable):
    """同一旧版本只能发布一次。失败写入、并发竞争及服务重启均保留可读的有效清单。"""
    with tempfile.TemporaryDirectory(prefix="pbsync-dav-") as folder, socket.socket() as reserved:
        reserved.bind(("127.0.0.1", 0))
        port = reserved.getsockname()[1]
        reserved.close()
        create = {"If-None-Match": "*"}
        with serve(executable, folder, port):
            assert request(port, "GET", "bookmarks/space.pbsync")[0] == 404
            assert request(port, "GET", "vault/space.pbsync")[0] == 404
            assert not (Path(folder) / "bookmarks").exists() and not (Path(folder) / "vault").exists()
            payload = b"synthetic sealed record"
            name = hashlib.sha256(payload).hexdigest() + ".pbo"
            assert request(port, "PUT", name, b"wrong", **create)[0] == 400
            assert request(port, "PUT", name, payload, **create)[0] == 201
            assert request(port, "GET", name)[2] == payload
            assert request(port, "PUT", MANIFEST, b"one")[0] == 428
            assert request(port, "PUT", MANIFEST, b"on", **create, **{"Content-Range": "bytes 0-1/3"})[0] == 400
            assert request(port, "PUT", MANIFEST, b"one", **create)[0] == 201
            code, initial, body = request(port, "GET", MANIFEST)
            assert code == 200 and body == b"one" and initial and initial.startswith('"')
            assert request(port, "GET", MANIFEST, **{"If-None-Match": initial})[0] == 304
            assert request(port, "PUT", name, payload, **{"If-Match": initial})[0] == 428
            def update(data):
                return request(port, "PUT", MANIFEST, data, **{"If-Match": initial})[0]
            choices = [b"left", b"right"]
            with ThreadPoolExecutor(max_workers=2) as pool:
                results = list(pool.map(update, choices))
            assert sorted(results) == [204, 412]
            committed = request(port, "GET", MANIFEST)
            assert committed[1] != initial and committed[2] == choices[results.index(204)]
        with serve(executable, folder, port):
            assert request(port, "GET", MANIFEST) == committed
            assert request(port, "PUT", MANIFEST, b"outdated", **{"If-Match": initial})[0] == 412
            assert request(port, "GET", MANIFEST) == committed


def verify_client(executable, client, node=None):
    """服务目录与客户端配置目录分开，验证客户端可以从另一会话解锁同一远端保险库。"""
    with tempfile.TemporaryDirectory() as server, tempfile.TemporaryDirectory() as profile:
        with socket.socket() as reserved:
            reserved.bind(("127.0.0.1", 0))
            port = reserved.getsockname()[1]
        with serve(executable, server, port):
            address = f"http://127.0.0.1:{port}/dav/"
            subprocess.run([client, address, profile], check=True, timeout=60)
            if node:
                subprocess.run([node, Path(__file__).with_name("browser_remote_check.mjs"), address], check=True, timeout=60)
                subprocess.run([client, address, profile, "--verify-browser"], check=True, timeout=60)
        # 使用新目录恢复完整备份，验证缺块拒绝、回执丢失以及禁止覆盖已有清单。
        with tempfile.TemporaryDirectory() as restored, tempfile.TemporaryDirectory() as source:
            subprocess.run([client.with_name("UnifiedVaultCheck.exe"), source],check=True,timeout=60)
            with serve(executable, restored, port):
                subprocess.run([client,address,Path(source)/"backup.pbsync","--restore-backup"],check=True,timeout=90)
        with tempfile.TemporaryDirectory() as apple, tempfile.TemporaryDirectory() as remote:
            with serve(executable,remote,port):
                subprocess.run([client.with_name("AppleAbiCheck.exe"),apple,address],check=True,timeout=60)
        for obj in Path(server).glob("*.p*"):
            assert b"remote-only-password" not in obj.read_bytes()


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("executable", type=Path)
    parser.add_argument("--client", type=Path)
    parser.add_argument("--node", type=Path)
    args = parser.parse_args()
    verify(args.executable.resolve())
    if args.client:
        verify_client(args.executable.resolve(), args.client.resolve(), args.node)
    print("WebDAV vault publication, concurrency and restart passed")
