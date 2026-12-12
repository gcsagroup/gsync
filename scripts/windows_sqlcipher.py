"""构建随 Windows 客户端静态链接的 SQLCipher；源文件须与四端共用的发行快照一致。"""
from __future__ import annotations

import hashlib
import os
from pathlib import Path
import shutil

from build import ROOT, run


def build_sqlcipher(target: Path, compiler: str, log: Path) -> tuple[Path, list[str]]:
    """使用目标 MinGW 的 OpenSSL 静态库，禁止退回普通 SQLite 或宿主机的动态库。"""
    vendor = ROOT / "Sources" / "SQLCipher"
    include = target / "deps" / "sqlcipher"
    include.mkdir(parents=True, exist_ok=True)
    # 把跨端同一份 SQL 模板嵌入客户端，复制单个 EXE 也能建立新库。
    schema = (ROOT / 'Sources/VaultFormat/schema.sql').read_text(encoding='utf-8')
    (include / 'sql_vault_schema.hpp').write_text('R"pbsync(' + schema + ')pbsync"',encoding='utf-8')
    for name, expected in (
        ("sqlite3.c", "db565bf8e296879ea1056b77e2ea57a36c3272c0c17f93bbc893614628984c7b"),
        ("sqlite3.h", "e36eb6ed4de77e56a633866a8f84ed339785662d0cf79cf099f420b638bf28ec"),
    ):
        data = (vendor / ("include" if name.endswith(".h") else "") / name).read_bytes()
        if hashlib.sha256(data).hexdigest() != expected:
            raise ValueError(f"SQLCipher 源文件校验失败：{name}")
        output = include / name
        if not output.is_file() or output.read_bytes() != data:
            output.write_bytes(data)
    gcc = Path(shutil.which(compiler) or compiler).resolve()
    openssl = Path(os.environ.get("PBSYNC_MINGW_OPENSSL", gcc.parent.parent / "opt"))
    crypto = openssl / "lib" / "libcrypto.a"
    if not crypto.is_file():
        raise ValueError("请将 PBSYNC_MINGW_OPENSSL 指向目标 MinGW 的 OpenSSL 静态开发包。")
    output = target / "sqlcipher.o"
    run([str(gcc), "-std=gnu11", "-O2", "-DNDEBUG", "-DSQLITE_HAS_CODEC", "-DSQLITE_TEMP_STORE=3",
         "-DSQLITE_THREADSAFE=1", "-DSQLITE_OMIT_LOAD_EXTENSION", "-DSQLITE_EXTRA_INIT=sqlcipher_extra_init",
         "-DSQLITE_EXTRA_SHUTDOWN=sqlcipher_extra_shutdown", "-I" + str(openssl / "include"),
         "-c", str(include / "sqlite3.c"), "-o", str(output)], log)
    zlib = openssl / "lib" / "libz.a"
    return include, [str(output), str(crypto), str(zlib) if zlib.is_file() else "-lz"]
