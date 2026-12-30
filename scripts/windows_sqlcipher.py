"""构建随 Windows 客户端静态链接的 SQLCipher；源文件须与四端共用的发行快照一致。"""
from __future__ import annotations

import hashlib
import os
from pathlib import Path
import shutil
import tempfile

from build import ROOT, run


def _matches(path: Path, data: bytes) -> bool:
    """按块比较已有产物，避免再次整份加载大型源文件。链接不作为可复用的构建输入。"""
    if path.is_symlink() or not path.is_file() or path.stat().st_size != len(data):
        return False
    buffer = memoryview(data)
    block = 256 * 1024
    with path.open('rb') as existing:
        for offset in range(0, len(data), block):
            if existing.read(block) != buffer[offset:offset + block]:
                return False
        return not existing.read(1)


def _verified_inputs() -> dict[str, bytes]:
    """先核对整套固定快照，再允许替换构建输入，避免头文件校验失败时混入另一版源码。"""
    vendor = ROOT / "Sources" / "SQLCipher"
    schema = (ROOT / 'Sources/VaultFormat/schema.sql').read_text(encoding='utf-8')
    if ')pbsync"' in schema:
        raise ValueError("SQL 模板与 C++ 原始字符串分隔符冲突")
    inputs = {'sql_vault_schema.hpp': ('R"pbsync(' + schema + ')pbsync"').encode('utf-8')}
    for name, expected in (
        ("sqlite3.c", "db565bf8e296879ea1056b77e2ea57a36c3272c0c17f93bbc893614628984c7b"),
        ("sqlite3.h", "e36eb6ed4de77e56a633866a8f84ed339785662d0cf79cf099f420b638bf28ec"),
    ):
        data = (vendor / ("include" if name.endswith(".h") else "") / name).read_bytes()
        if hashlib.sha256(data).hexdigest() != expected:
            raise ValueError(f"SQLCipher 源文件校验失败：{name}")
        inputs[name] = data
    return inputs


def build_sqlcipher(target: Path, compiler: str, log: Path) -> tuple[Path, list[str]]:
    """每次用目标 MinGW 和静态 OpenSSL 编译，只有成功且内容变化时才替换供链接使用的对象。"""
    gcc = Path(shutil.which(compiler) or compiler).resolve()
    openssl = Path(os.environ.get("PBSYNC_MINGW_OPENSSL", gcc.parent.parent / "opt"))
    crypto = openssl / "lib" / "libcrypto.a"
    if not crypto.is_file():
        raise ValueError("请将 PBSYNC_MINGW_OPENSSL 指向目标 MinGW 的 OpenSSL 静态开发包。")
    include = target / "deps" / "sqlcipher"
    include.mkdir(parents=True, exist_ok=True)
    output = target / "sqlcipher.o"
    # 同卷临时文件逐个原子替换。保持未变文件的时间戳，避免触发无关的 C++ 重编译和重链接。
    with tempfile.TemporaryDirectory(dir=target, prefix="sqlcipher-") as work:
        staging = Path(work)
        for name, data in _verified_inputs().items():
            if not _matches(include / name, data):
                staged = staging / name
                staged.write_bytes(data)
                staged.replace(include / name)
        pending = staging / output.name
        run([str(gcc), "-std=gnu11", "-O2", "-DNDEBUG", "-DSQLITE_HAS_CODEC", "-DSQLITE_TEMP_STORE=3",
             "-DSQLITE_THREADSAFE=1", "-DSQLITE_OMIT_LOAD_EXTENSION", "-DSQLITE_EXTRA_INIT=sqlcipher_extra_init",
             "-DSQLITE_EXTRA_SHUTDOWN=sqlcipher_extra_shutdown", "-I" + str(openssl / "include"),
             "-c", str(include / "sqlite3.c"), "-o", str(pending)], log)
        if not pending.is_file() or not pending.stat().st_size:
            raise ValueError("编译器未生成 SQLCipher 对象文件")
        if not _matches(output, pending.read_bytes()):
            pending.replace(output)
    return include, [str(output), str(crypto), "-lz"]
