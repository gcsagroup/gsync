# PB Sync Windows

Windows 客户端和 WebDAV 服务端使用 Qt 6、C++ 与 Qt Quick Controls 的 FluentWinUI3 样式。已有本地 `.pbsync` 文件、WebDAV 目录、浏览器配对和目录配置沿用原格式。

## 构建和运行

在 Windows x64 安装 Qt 6.8 或更高版本的桌面 MinGW 套件、配套的 MinGW x64、CMake、Ninja 和 Python 3。构建使用仓库固定的 SQLCipher 源码，以及目标 MinGW 的 OpenSSL 静态开发包与 zlib。

```powershell
python -B scripts/build-windows.py --tests
```

脚本从 `C:/Qt` 查找套件。自定义安装可设置 `PBSYNC_QT` 指向套件目录，`PBSYNC_MINGW_BIN` 指向同版本编译器的 `bin` 目录，`PBSYNC_MINGW_OPENSSL` 指向包含 `include` 和 `lib/libcrypto.a` 的目录。构建完成后，将整个 `build/windows-qt/app/` 目录复制到目标机器。客户端入口为 `PBsync.exe`，服务端入口为 `PBsync-WebDAV.exe`，二者共用随包的 Qt DLL、平台插件及 QML 模块。

`--tests` 在隔离的 Windows 桌面使用临时保险库、临时配置和回环服务，验证 Qt 界面、库格式兼容和发布目录冷启动。截图输出到 `build/windows-qt/previews/`。两套正式程序沿用原来的单实例锁，冷启动验收需要本会话中的 PB Sync 客户端与服务端均已退出。

## 打开保险库

首页可以打开本地文件、新建保险库或连接 WebDAV。选择最近使用的库后，用主密码或恢复密钥解锁。会话内已启用 Windows Hello 的本地库也可以使用系统验证。连接远端时先填写目录地址和服务器账号。空目录会直接进入新建页，已有库则进入解锁页。保险库密码由客户端使用，服务端接收加密数据。

在「密码库」中就地新增或编辑登录条目，可打开网站、复制字段和预览密码。首页和侧栏均可打开独立密码生成器，编辑密码时还可将生成结果填入草稿。收藏夹支持按目录分页、搜索、移动、排序、回收站和网页工具。网页工具可勾选要检测或导出的收藏网址。

## 连接与备份

「连接与备份」提供切换远端库、完整加密备份、恢复到新文件、从本地库恢复到空 WebDAV 目录，以及保存恢复密钥。已有远端库使用它自己的主密码或恢复密钥。将本地数据放入空目录时，选择「恢复到 WebDAV」并设置目标库主密码。

### 连接 Edge、Chrome 或 Firefox 收藏夹

在「连接与备份」中选择浏览器。首次安装时，向导会打开对应浏览器的扩展管理页并给出随程序交付的扩展位置。Edge、Chrome 使用开发者模式加载扩展目录，Firefox 加载临时附加组件的 `manifest.json`。已有扩展可选择「直接连接」。首次同步会合并双方书签，网站凭据另行按网站授权。

### Windows WebDAV 服务窗体

在 `PBsync-WebDAV.exe` 中选择监听地址、端口和数据目录，填写用户名及密码后启动服务。HTTPS 使用本机 HTTP.sys 的证书绑定。默认目录和自定义目录可同时连接，停止时显示 `/dav/`、`/dav/work/` 等相对路径，启动后可选中或复制完整地址。默认行的加号添加目录名，自定义行的移除操作只撤销地址。系统托盘可用时，关闭窗口继续提供服务，「退出程序」结束服务进程。

## 源码与兼容构建

`qt/qml/` 定义窗口和交互，`qt/session.cpp` 管理解锁会话，`qt/library.cpp` 管理条目，`qt/integrations.cpp` 连接浏览器宿主，`qt/service.cpp` 管理服务生命周期。持久化、Windows Hello、浏览器协议及 HTTP.sys 请求处理沿用 `Sources/UnifiedVault/`、`src/` 和 `webdav/` 中的 C++ 实现。

使用 `python -B scripts/build-windows.py --legacy` 可单独构建原 Win32 界面，对应的验收工具和历史操作说明见 [Win32 维护版](README-win32.md)。
