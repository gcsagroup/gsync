"""使用专用 Android 模拟器与 Windows 正式存储实现双向验证。仅传输测试程序生成的合成保险库。"""
import argparse
import socket
import subprocess
import tempfile
import uuid
from pathlib import Path
from webdav_vault_check import serve

PACKAGE = "org.gcsa.pbsync"
RUNNER = PACKAGE + ".test/org.gcsa.pbsync.android.VaultInteropTest"


def verify(options):
    """验证 Windows 写入、Android 修改、Windows 再读，并以相同方式验证远端对象事务。"""
    if not options.serial.startswith("emulator-"):
        raise ValueError("此测试只在专用模拟器上运行")
    adb = [str(options.adb), "-s", options.serial]
    def call(args, **kwargs):
        return subprocess.run(args, check=True, timeout=120, **kwargs)

    def instrument(expected, *arguments):
        result = call([*adb, "shell", "am", "instrument", "-w", "-r", *arguments, RUNNER],
                      capture_output=True, encoding="utf-8", errors="replace")
        if "verification=" + expected not in result.stdout or "INSTRUMENTATION_CODE: -1" not in result.stdout:
            raise RuntimeError(result.stdout)

    # 进程内使用私有 cache 文件；不通过共享存储中转口令或修改用户的保险库目录。
    filename = "cache/windows-fixture.gsync"
    call([*adb, "shell", "run-as", PACKAGE, "mkdir", "-p", "cache"])
    with tempfile.TemporaryDirectory(prefix="pbsync-android-") as root:
        folder = Path(root)
        call([options.local, root])
        original = folder / "中文保险库.gsync"
        updated = folder / "android.gsync"
        transfer = "/data/local/tmp/pbsync-" + uuid.uuid4().hex
        try:
            # Windows 版 adb shell 的 stdin 可被控制字节截断。push 使用 ADB 的二进制文件传输协议。
            call([*adb, "push", str(original), transfer])
            call([*adb, "shell", "cat", transfer, "|", "run-as", PACKAGE, "dd", "of=" + filename])
            length = call([*adb, "shell", "run-as", PACKAGE, "stat", "-c", "%s", filename], capture_output=True)
            if int(length.stdout) != original.stat().st_size:
                raise RuntimeError("模拟器收到的测试文件不完整")
            instrument("local-vault-passed")
            with updated.open("wb") as target:
                call([*adb, "exec-out", "run-as", PACKAGE, "cat", filename], stdout=target)
            call([options.local, updated, "--verify-android"])
        finally:
            call([*adb, "shell", "run-as", PACKAGE, "rm", "-f", filename])
            call([*adb, "shell", "rm", "-f", transfer])
        instrument("local-vault-passed")
        instrument("landing-passed", "-e", "landing", "true")
        instrument("detail-passed", "-e", "detail", "true")
        instrument("recovery-passed", "-e", "recovery", "true")
        with socket.socket() as reserved:
            reserved.bind(("127.0.0.1", 0))
            port = reserved.getsockname()[1]
        server = folder / "server"
        profile = folder / "remote-client"
        server.mkdir()
        profile.mkdir()
        address = f"http://127.0.0.1:{port}/dav/"
        with serve(options.service, str(server), port):
            call([options.remote, address, profile])
            binding = "tcp:" + str(port)
            call([*adb, "reverse", "--no-rebind", binding, binding])
            try:
                instrument("direct-webdav-passed", "-e", "server", address)
            finally:
                call([*adb, "reverse", "--remove", binding])
            call([options.remote, address, profile, "--verify-android"])
        restored=folder / "android-restored"
        restored.mkdir()
        with serve(options.service,str(restored),port):
            call([*adb,"reverse","--no-rebind",binding,binding])
            try:
                instrument("remote-restore-passed","-e","restoreServer",address)
            finally:
                call([*adb,"reverse","--remove",binding])
            call([options.remote,address,profile,"--verify-android"])
        # 每个用例都使用空的独立目录，避免把双向绑定误接到直连或恢复测试的库上。
        for role in ("syncServer", "syncUi"):
            target = folder / role
            target.mkdir()
            with serve(options.service, str(target), port):
                call([*adb, "reverse", "--no-rebind", binding, binding])
                try:
                    if role == "syncUi":
                        instrument("sync-ui-passed", "-e", role, address)
                    else:
                        instrument("sync-passed", "-e", role, address)
                        call([options.remote, address, profile, "--verify-android"])
                finally:
                    call([*adb, "reverse", "--remove", binding])
    print("Windows / Android SQLCipher, direct WebDAV, restore and bidirectional sync passed")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--serial", required=True)
    parser.add_argument("--adb", required=True, type=Path)
    parser.add_argument("--local", type=Path, default=Path("build/windows/UnifiedVaultCheck.exe"))
    parser.add_argument("--remote", type=Path, default=Path("build/windows/RemoteVaultCheck.exe"))
    parser.add_argument("--service", type=Path, default=Path("build/windows/Gsync-Server.exe"))
    verify(parser.parse_args())
