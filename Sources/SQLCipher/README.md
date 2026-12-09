# SQLCipher 源码

本目录保存 SQLCipher 4.21.0 官方源码生成的 C 合并文件和公开头文件。上游提交为 `367f8d64f4252a7c1dd478a56ebe4b31c66b1867`，原始许可见 LICENSE.txt。[SQLCipher 4.21.0](https://github.com/sqlcipher/sqlcipher/tree/v4.21.0)

在该提交的干净检出中运行 `nmake /f Makefile.msc sqlite3.c` 可生成这两个文件。Windows 构建脚本校验源文件 SHA-256，并用目标编译器和 OpenSSL 编译。OpenSSL 的再分发许可保存在 OpenSSL-LICENSE.txt。

macOS 和 iOS 通过 SwiftPM 编译同一份源码，使用系统 CommonCrypto。
