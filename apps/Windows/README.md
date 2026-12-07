# PBsync Windows

Windows x64 客户端使用 C++ 和 Win32。编译器的 C++ 标准库与线程库静态链接，发布物是一个 `PBsync.exe`。程序使用 Windows 自带的 WinHTTP、CNG、系统控件和 Universal CRT API，用户可以直接启动 EXE。收藏夹导出 PDF 时会调用已安装的 Microsoft Edge 或 Google Chrome，在单独的临时浏览器配置中排版离线网页。

主窗口采用无边框布局，普通窗口用细线标出边缘，最大化时内容铺满工作区。拖动侧栏锁标识或顶部空白区可以移动窗口，双击可最大化或还原，拖动边缘可调整大小。侧栏、收藏目录和条目列表都用实心图标标识选中项，其余图标使用线框。锁定和首次连接页使用覆盖整个窗口的浅绿色渐变，中央大锁下方可解锁、连接 WebDAV 或打开加密备份。

「同步与连接」将收藏夹和密码库分开显示，每个空间都有自己的连接状态和同步操作。页首开关控制定时同步，浏览器收藏夹的配对操作在下方独立显示。窗口变窄时，两个空间改为上下排列。

主窗口和 WebDAV 窗体在顶部窗口控制区下方预留 16 个逻辑像素。打开解锁、编辑、确认或提示等应用内对话框时，宿主窗口会变暗。弹窗共用浅绿色标题区、独立轮廓和底部操作区，可用回车确认、Esc 取消。

新增、编辑以及移到回收站的确认框共用无边框窗口。打开前按主窗口中心和屏幕工作区确定位置。拖动标题可以移动窗口，点右上角关闭或按 Esc 可以取消。在删除确认框选择「移到回收站」后，仍可从回收站恢复收藏或密码。

解锁收藏夹后，点「网页工具…」可批量检测网址或导出 HTML、PDF、Markdown。每批保存在所选目录的新文件夹中。如有资源缺失，在结果窗口的「缺失资源明细」中展开对应网页，即可看到名称、完整网址和失败原因。[网页工具使用说明](../../README.md#收藏夹网页工具)

## 构建和验收

在仓库根目录运行，构建机需要 MinGW-w64 x64 工具链和 Python 3。原生 Windows 构建需把工具链的 `bin` 目录加入 PATH。

```sh
python3 -B scripts/build-windows.py --tests
```

输出路径为 `build/windows/PBsync.exe`，构建号沿用仓库版本登记。编译用 JSON 头文件版本和摘要固定，MIT 许可作为资源随 EXE 保存。`build/windows/imports.txt` 记录 DLL 导入检查。交叉编译输出需在 Windows x64 上实测。

测试选项还会生成 `VaultCheck.exe`、`WindowCheck.exe`、`BookmarkWebCheck.exe` 和 `WebDavAddressCheck.exe`，都位于 `build/windows`。`WindowCheck.exe` 可在无桌面会话中绘制截图。`BookmarkWebCheck.exe` 使用测试网页验证并发检测、三种格式导出和 PDF 回读。`tests/ui-check.ps1` 驱动 Windows 实际控件，`tests/fixture-dav.ps1` 在回环地址提供隔离样本服务。`PBsync.exe` 可单独复制和启动。

在 Windows 上安装 Python 的 `cryptography` 依赖后，运行 `python -B apps/Windows/tests/silent_sync_check.py` 可用临时保险库检查空页与内容页的重绘次数、增删动画、搜索、窗口定位和同步期间的编辑。

### Windows WebDAV 服务窗体

双击 `build/windows/PBsync-WebDAV.exe`，在同一个窗体内选择监听地址，填写端口、目录、用户名和密码。默认使用 HTTP，需要 TLS 时勾选「启用 HTTPS」，然后点「启动服务」。把窗体显示的收藏夹地址或密码库地址复制到 PBsync 客户端的「同步与连接」，填写相同的 WebDAV 凭据。库的主密码仍由客户端用于解密。

窗体与 PBsync 共用浅绿色渐变、标题栏和普通窗口的细边线。「服务设置」和「客户端连接地址」在普通宽度下纵向排列，宽窗口并排显示。拖动顶部空白区可移动窗口，双击可最大化或还原，拖动边缘可调整大小。

默认使用 HTTP，监听地址按可用的有线网卡、Wi-Fi、其他网卡依次选择。没有可用的网卡地址时回退到 `127.0.0.1`，也可以手动选择回环地址，仅在本机端口 49176 提供服务。切换 HTTPS 会保留仍可用的已选地址。新目录会自动建立 `bookmarks` 和 `vault` 两个子目录，也可直接选择已有的 `build/webdav-demo`。密码仅在本次进程中使用。

标题右侧显示「已停止」「运行中」或「正在停止」，设置区按需显示错误原因。关闭或最小化窗口会收起到系统托盘，当前服务继续运行。绿色播放图标表示运行中，灰色方块表示已停止。点击图标可打开窗口，右键可启停服务、复制两个库的连接地址或退出程序。选择「退出程序」会停止监听并移除图标。

虚拟机访问时选择宿主机网卡地址。勾选 HTTPS 后默认端口为 49177，需要下节所述的 HTTP.sys 证书绑定和客户端信任。取消勾选并选择私网地址时，使用局域网 HTTP 测试端口 49178。监听权限和防火墙须允许所选地址及端口。

WebDAV 窗体和服务均由 C++ / Win32 实现，复用 PBsync 的标题栏、字体、配色与 MinGW-w64 构建。运行 `python -B scripts/build-windows.py` 可同时生成两个独立 EXE。服务在本进程调用 Windows HTTP Server API，运行时无需 PowerShell、.NET 或 Python。

构建后运行 `python -B apps/Windows/tests/webdav_window_check.py`，使用临时目录和回环端口验证窗体、托盘菜单、认证读写和上传中断后的重试。`WebDavAddressCheck.exe` 可离线验证多网卡优先级和回环回退。下节的 PowerShell 脚本仅为已有命令提供兼容入口，通过匿名管道传入测试配置，使用同一个原生服务。

### 从虚拟机测试 WebDAV

实体机和虚拟机使用同一个 `build/windows/PBsync.exe`。测试服务的 `-Seed` 目录下应分别有 `bookmarks/space.pbsync` 和 `vault/space.pbsync`，两份文件对应不同的示例库。

在宿主机为测试端口配置 HTTP.sys 服务器证书绑定，证书的主题备用名称须包含虚拟机实际访问的宿主机 IP。将公钥证书或签发它的测试根证书导入测试虚拟机的受信任根证书存储，并为虚拟机所在网段放行该 TCP 端口。用运行服务的 Windows 用户执行以下命令，目录和端口应与测试环境一致。

```powershell
# 首次运行时为虚拟机设置独立的 WebDAV 凭据，凭据文件由当前 Windows 用户加密保存。
Get-Credential | Export-Clixml -LiteralPath .\build\webdav-demo\vm-credential.xml
.\apps\Windows\tests\fixture-dav.ps1 -Seed (Resolve-Path .\build\webdav-demo) -Port 49177 -HttpsCredentialFile .\build\webdav-demo\vm-credential.xml
```

虚拟机的「同步与连接」页分别填写 `https://宿主机IP:49177/dav/bookmarks/` 或 `https://宿主机IP:49177/dav/vault/`。WebDAV 凭据用于访问服务，库的主密码用于解密对应示例。

**局域网 HTTP 测试**使用端口 `49178`，在客户端直接填写宿主机的私网 IPv4 地址。支持 `10.0.0.0/8`、`172.16.0.0/12` 和 `192.168.0.0/16`。

在宿主机为明文测试单独导出示例凭据，并在隔离的测试网段放行 TCP 49178。HTTP 会以明文传输 WebDAV 凭据，只使用测试账号和示例库。

```powershell
# 首次运行时使用专用于 HTTP 测试的账号和密码。
Get-Credential | Export-Clixml -LiteralPath .\build\webdav-demo\vm-http-credential.xml
.\apps\Windows\tests\fixture-dav.ps1 -Seed (Resolve-Path .\build\webdav-demo) -Port 49178 -VmHttpCredentialFile .\build\webdav-demo\vm-http-credential.xml
```

将 `PBsync.exe` 复制到虚拟机，分别填写 `http://宿主机IP:49178/dav/bookmarks/` 或 `http://宿主机IP:49178/dav/vault/`。

## 数据与同步

收藏夹和密码库在后台静默同步。无变化时保留当前页面、选择和滚动位置。当前目录或搜索结果有新增、删除时，仅变动行移入或移出；关闭 Windows 动画后直接显示最终结果。同步错误显示在对应空间的状态栏。

收藏夹、密码库和同步状态各有独立页面。客户端复用 PBsync v1 备份、主密码、恢复密钥和 WebDAV 版本文件。保险库与设备标识位于 `%LOCALAPPDATA%\PBsync`。旧备份可直接打开，同一路径已有副本时恢复操作会提示保留当前副本。

解锁并连接后，已连接空间会轮流定时同步，保存修改后也会尝试上传。重开应用后需要再次解锁和连接。WebDAV 默认使用 HTTPS，HTTP 可用于本机回环和上述局域网测试地址。浏览器、KeePass 和 1Password 来源适配需按各来源单独验收。

## 连接 Edge 收藏夹

1. 运行 `python3 -B scripts/package-extension.py` 生成书签扩展，或解压已生成的 `pbsync-chromium-bookmarks.zip`。在 `edge://extensions/` 开启开发人员模式，加载解包目录并复制扩展 ID。
2. 在当前 Windows 用户的 PowerShell 里运行一次注册脚本。

   ```powershell
   .\scripts\install-native-host-windows.ps1 -Browser Edge -Exe 'C:\PBsync\PBsync.exe' -ExtensionId '<扩展 ID>'
   ```

3. 解锁 Windows PBsync 收藏夹，在「同步与连接」中点击「复制配对密钥」。在扩展弹窗粘贴密钥，选择「连接并预览」后确认首次合并。

后续通过书签事件和定时任务同步。保持 PBsync 运行并解锁收藏夹，浏览器可后台读写；锁定收藏夹后连接暂停。Windows 配对密钥由已解锁的保险库和本机身份派生，授权记录独立保存。密码库数据仍通过 App 管理。

本机消息宿主由浏览器启动同一个 `PBsync.exe`，注册信息和扩展权限只包括需要接入的浏览器和扩展。卸载当前用户的 Edge 注册可运行 `install-native-host-windows.ps1 -Browser Edge -Remove`。扩展安装和首次确认使用浏览器自己的界面。[Microsoft Edge 本机消息](https://learn.microsoft.com/en-us/microsoft-edge/extensions/developer-guide/native-messaging)
