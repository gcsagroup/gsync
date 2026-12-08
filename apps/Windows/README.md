# PBsync Windows

Windows x64 客户端使用 C++ 和 Win32。编译器的 C++ 标准库与线程库静态链接，发布物是一个 `PBsync.exe`。程序使用 Windows 自带的 WinHTTP、CNG、系统控件和 Universal CRT API，用户可以直接启动 EXE。收藏夹导出 PDF 时会调用已安装的 Microsoft Edge 或 Google Chrome，在单独的临时浏览器配置中排版离线网页。

同一 Windows 登录会话只打开一个 PBsync 客户端。再次双击 EXE 或启动改名后的副本，都会唤起已有窗口。窗口已最小化时会还原，正在编辑或解锁时会回到当前弹窗并保留输入。WebDAV 服务可以同时运行，浏览器扩展也能独立启动所需的后台宿主。

主窗口采用无边框布局，普通窗口用细线标出边缘，最大化时内容铺满工作区。拖动侧栏锁标识或顶部空白区可以移动窗口，双击可最大化或还原，拖动边缘可调整大小。侧栏、收藏目录和条目列表都用实心图标标识选中项，其余图标使用线框。锁定和首次连接页使用覆盖整个窗口的浅绿色渐变，首屏提供打开保险库、新建保险库和连接 WebDAV。最近一次成功打开的位置下方可直接输入主密码。

主窗口、弹窗和 WebDAV 窗体的标签、标题和按钮共用微软雅黑 UI。字段标签和状态说明使用 15 逻辑像素，正文和按钮使用 16 逻辑像素。标题、列表、勾选项和按钮文字按窗口当前 DPI 绘制字形轮廓。原生输入框、下拉选项和报告树优先使用系统已安装的 Noto Sans SC，依次回退到等线和微软雅黑 UI，并采用灰阶平滑。

收藏夹页首可搜索、新增和锁定，Windows Hello 位于左侧栏底部。内容面板显示当前目录和条目数，网址位于收藏名称下方。蓝色书签与琥珀色文件夹区分两类条目。鼠标点选导航和列表时只显示选中底色与实心图标，使用 Tab 或方向键时另有短竖标提示焦点。

双击内容列表中的目录可直接进入。单击会立即选中目录，底部操作按钮在系统双击间隔结束后显示。使用方向键选中目录时，操作按钮立即可用。

左侧收藏目录默认展开。有子目录的行会显示箭头，点箭头或双击目录名称可收起、展开该分支，单击名称可查看内容。焦点在目录栏时，按 ← 收起或返回父目录，按 → 展开或进入第一个子目录。折叠状态保留到本次锁定，从搜索结果打开目录会展开其所在路径。

开关、圆角按钮、卡片、输入框外框、状态点和目录图标使用 Windows 自带的 GDI+ 抗锯齿绘制，窗口标识按显示大小选取图层。切换标签时，页面立即切换，绿色选中背景在侧栏滑到新标签。连续点选时从当前位置转向，关闭 Windows 动画后直接定位。在收藏夹和密码库的首次连接页之间切换时，共用的操作按钮保留原位。

「同步与连接」显示当前保险库的位置和独立的浏览器配对入口。

主窗口和 WebDAV 窗体在顶部窗口控制区下方预留 16 个逻辑像素。打开和取消解锁框或 Windows Hello 主密码确认框时，焦点由弹窗接管，背景保持原有亮度。编辑、删除确认和提示框打开时，宿主窗口会变暗。弹窗共用浅绿色标题区、独立轮廓和底部操作区，可用回车确认、Esc 取消。

本地保险库的收藏夹和密码共用一次 Windows Hello 授权。点侧栏的「启用」，先输入当前库的主密码，再在 Windows 安全窗口完成本人验证。启用后点应用内的「锁定」，即可用 Windows Hello 再次打开该库。授权保留到退出 PBsync，取消系统验证时仍可使用主密码。

新增、编辑以及移到回收站的确认框共用无边框窗口。打开前按主窗口中心和屏幕工作区确定位置。拖动标题可以移动窗口，点右上角关闭或按 Esc 可以取消。在删除确认框选择「移到回收站」后，仍可从回收站恢复收藏或密码。

解锁收藏夹后，点「网页工具…」可批量检测网址或导出 HTML、PDF、Markdown。每批保存在所选目录的新文件夹中。如有资源缺失，在结果窗口的「缺失资源明细」中展开对应网页，即可看到名称、完整网址和失败原因。[网页工具使用说明](../../README.md#收藏夹网页工具)

收藏目录以「收藏夹栏」和「其他收藏夹」为顶层。Firefox 的「书签工具栏」与该栏对应，「书签菜单」和「移动设备书签」各自保留层级。在没有相应系统目录的浏览器里，这两个目录有内容时会出现在「其他收藏夹」下。

## 构建和验收

在仓库根目录运行，本机使用 MinGW-w64 GCC 15.1.0 和 Python 3.12.14。脚本检查 PATH 和常用安装目录中的工具链，保存选中版本到构建日志；所用 MinGW 需提供 OpenSSL 静态开发包和 zlib。

```sh
python3 -B scripts/build-windows.py --tests
```

输出路径为 `build/windows/PBsync.exe`，构建号沿用仓库版本登记。编译用 JSON 头文件版本和摘要固定，MIT 许可作为资源随 EXE 保存。`build/windows/imports.txt` 记录 DLL 导入检查。交叉编译输出需在 Windows x64 上实测。

测试选项还会生成 `VaultCheck.exe`、`WindowCheck.exe`、`BookmarkWebCheck.exe` 和 `WebDavAddressCheck.exe`，都位于 `build/windows`。`WindowCheck.exe` 可在无桌面会话中绘制截图。`BookmarkWebCheck.exe` 使用测试网页验证并发检测、三种格式导出和 PDF 回读。`tests/ui-check.ps1` 驱动 Windows 实际控件，`tests/fixture-dav.ps1` 在回环地址提供隔离样本服务。`PBsync.exe` 可单独复制和启动。

运行 `UnifiedVaultCheck.exe <空测试目录>` 可检查两个视图共享同一份 SQLCipher 文件、错误解锁、事务冲突、删除恢复和无关密文页保持原样。加 `--measure` 可生成 1 万条和 10 万条合成账号，报告 21 次解锁、站点查询和标题编辑的中位数、P95 及进程写入字节数。直连互通测试同时启动临时服务、原生客户端和 Node.js，命令见下节。

使用 `--tests` 构建后，运行 `build/windows/ControlRenderCheck.exe` 可检查 100%、125%、150%、200% 缩放下的解锁标签、恢复密钥复选框、原生输入文字、按钮、列表省略与裁剪、多行提示和侧栏动画。测试还会用含表情的书签标题核对缺字回退。

运行 `python -B apps/Windows/tests/client_instance_check.py` 可用临时数据验证并发启动、最小化还原、保留弹窗输入和异常退出后的重新启动。可传入客户端 EXE 路径，并用 `--legacy` 指定旧版来验证升级时的窗口唤起。

### Windows WebDAV 服务窗体

双击 `build/windows/PBsync-WebDAV.exe`，选择数据目录，填写监听地址、端口和 WebDAV 凭据，按需启用 HTTPS。服务启动后，窗体与托盘的「复制保险库地址」均复制同一个 `/dav/` 地址。服务只接收密文对象和版本清单，保险库主密码由客户端处理。

该目录的 `manifest.pbv` 为版本清单，以密文 SHA-256 的十六进制摘要命名的 `.pbo` 文件为不可变对象，每个对象上限 2 MiB。创建使用 `If-None-Match: *`，清单更新使用读取时的强 ETag 和 `If-Match`。过期提交返回 412，缺少条件返回 428。服务独占数据目录，完整接收并刷盘后才发布新版本。

默认使用 HTTP，监听地址按可用的有线网卡、Wi-Fi、其他网卡依次选择。没有可用的网卡地址时回退到 `127.0.0.1`，也可以手动选择回环地址，本机 HTTP 默认端口为 49176。所有模式都可以在启动前填写 1 至 65535 的端口，服务停止后可以再次修改。切换 HTTPS 会保留仍可用的已选地址，并恢复该模式在本次会话填写的端口。服务在所选目录内直接保存版本清单和密文块。密码仅在本次进程中使用。

用户名框使用英文直输，支持英文字母、数字、空格和半角符号。含中文或全角字符的粘贴会整段拒绝，并保留原用户名和选区。WebDAV Basic 认证的用户名不能包含冒号。启动时如有参数需要修正，光标移到对应字段，字段标签旁显示具体原因。填对用户名、密码或端口后，提示自动消失。

标题右侧显示服务状态。「运行中」旁的绿点带有呼吸光环，关闭 Windows 动画后显示静态绿点。设置区按需显示错误原因。停止时按钮显示「启动服务」，运行时同一按钮显示「停止服务」，正在停止时暂时禁用。关闭或最小化窗口会收起到系统托盘，动画暂停，当前服务继续运行。托盘中的绿色播放图标表示运行中，灰色方块表示已停止。点击图标可打开窗口，右键可启停服务、复制保险库地址或退出程序。选择「退出程序」会停止监听并移除图标。

同一 Windows 登录会话只运行一个 WebDAV 实例。再次双击 EXE 会唤起已有窗口，包括收在托盘中的窗口。无窗口测试命令也共用实例锁，运行该命令前应先退出已有实例。

虚拟机访问时选择宿主机网卡地址。勾选 HTTPS 后默认端口为 49177，需要为所选端口配置下节所述的 HTTP.sys 证书绑定和客户端信任。取消勾选并选择私网地址时，局域网 HTTP 默认端口为 49178。监听权限和防火墙须允许所选地址及端口。

WebDAV 窗体和服务均由 C++ / Win32 实现，复用 PBsync 的标题栏、字体、配色与 MinGW-w64 构建。运行 `python -B scripts/build-windows.py` 可同时生成两个独立 EXE。服务在本进程调用 Windows HTTP Server API，运行时无需 PowerShell、.NET 或 Python。

运行 `python -B apps/Windows/tests/webdav_vault_check.py build/windows/PBsync-WebDAV.exe --client build/windows/RemoteVaultCheck.exe --node <node路径>` 验证浏览器和原生客户端交叉读写、统一入口、条件提交、并发竞争及服务重启。运行 `python -B apps/Windows/tests/webdav_window_check.py`，使用临时目录和回环端口验证窗体、托盘菜单、认证读写和上传中断后的重试。加 `--lan` 可用临时凭据在本机私网网卡上验证自定义端口。加 `--screenshot <PNG 路径>` 可保存初始窗体并检查输入框样式和运行状态动画。`WebDavAddressCheck.exe` 可离线验证多网卡优先级和回环回退。下节的 PowerShell 脚本仅为已有命令提供兼容入口，通过匿名管道传入测试配置，使用同一个原生服务。

运行 `python -B apps/Windows/tests/webdav_clipboard_check.py` 可验证并发启动、实例退出后的恢复，以及保险库复制按钮的实际剪贴板内容。该测试使用独立窗口站和临时数据目录，保留用户原有的剪贴板。

### 从虚拟机测试 WebDAV

实体机和虚拟机使用同一个 `build/windows/PBsync.exe`。测试服务的 `-Seed` 指向测试数据目录，可从客户端选择「在空目录中创建」。

在宿主机为测试端口配置 HTTP.sys 服务器证书绑定，证书的主题备用名称须包含虚拟机实际访问的宿主机 IP。将公钥证书或签发它的测试根证书导入测试虚拟机的受信任根证书存储，并为虚拟机所在网段放行该 TCP 端口。用运行服务的 Windows 用户执行以下命令，目录和端口应与测试环境一致。

```powershell
# 首次运行时为虚拟机设置独立的 WebDAV 凭据，凭据文件由当前 Windows 用户加密保存。
Get-Credential | Export-Clixml -LiteralPath .\build\webdav-demo\vm-credential.xml
.\apps\Windows\tests\fixture-dav.ps1 -Seed (Resolve-Path .\build\webdav-demo) -Port 49177 -HttpsCredentialFile .\build\webdav-demo\vm-credential.xml
```

从虚拟机首屏连接 `https://宿主机IP:49177/dav/`。WebDAV 凭据用于访问服务，保险库主密码用于解密。

**局域网 HTTP 测试**以下示例使用默认端口 `49178`。若修改端口，在客户端复制窗体给出的完整地址。支持 `10.0.0.0/8`、`172.16.0.0/12` 和 `192.168.0.0/16` 的私网 IPv4 地址。

在宿主机为明文测试单独导出示例凭据，并在隔离的测试网段放行 TCP 49178。HTTP 会以明文传输 WebDAV 凭据，只使用测试账号和示例库。

```powershell
# 首次运行时使用专用于 HTTP 测试的账号和密码。
Get-Credential | Export-Clixml -LiteralPath .\build\webdav-demo\vm-http-credential.xml
.\apps\Windows\tests\fixture-dav.ps1 -Seed (Resolve-Path .\build\webdav-demo) -Port 49178 -VmHttpCredentialFile .\build\webdav-demo\vm-http-credential.xml
```

将 `PBsync.exe` 复制到虚拟机，从首屏连接 `http://宿主机IP:49178/dav/`。

## 打开保险库

本地模式在所选路径读写同一 `.pbsync` 文件，收藏夹与密码共用事务和解锁会话。WebDAV 模式只在内存处理保险库内容。条目和索引以不可变密文对象保存到远端，清单的条件更新成功后才确认保存。选中「保存在 Windows 凭据管理器」可在下次连接时仅输入保险库主密码。

## 连接 Edge、Chrome 或 Firefox

本机配对时，在桌面客户端解锁保险库并选择目标浏览器。首次访问某个网站的凭据时，客户端单独询问是否授权。锁定后清除本次网站授权。

扩展也可从弹窗选择「WebDAV 直连」，授权所选主机并输入 WebDAV 凭据和保险库主密码。直连请求禁止重定向并关闭 HTTP 缓存。使用「同步收藏夹」合并原生书签，使用「查看此网站账号」「填充所选账号」或「确认保存当前表单」处理当前 HTTPS 网站的凭据。

**Edge 首次连接**

1. 点击「连接 Edge」，在向导中点「复制地址并打开 Edge」。如果 Edge 打开的是新标签页，在地址栏粘贴并回车。确认当前 Edge 配置，开启「开发人员模式」。窄窗口可点扩展页左上角的菜单找到这个开关，开启后再点一次菜单收起侧栏。
2. 在 Edge 点击「加载解压缩的扩展」。向导会在新打开的中、英文 Edge 专用选择框中填入并确认扩展目录。如果选择框仍然打开，点向导的「复制扩展目录」，粘贴到「文件夹」框后点「选择文件夹」。[Microsoft 的本地扩展安装说明](https://learn.microsoft.com/microsoft-edge/extensions-chromium/getting-started/extension-sideloading)
3. 保持收藏夹解锁。向导会在收到本次配对和同步回执后显示「已连接 Edge，书签同步完成」。如果扩展已安装并启用，可从第一步点「已安装，直接连接」，跳过加载目录。

**Chrome 首次连接**

1. 点「连接 Chrome」，再点「复制地址并打开 Chrome」。需要时在地址栏粘贴 `chrome://extensions/` 并回车。
2. 开启「开发者模式」，点击「加载未打包的扩展程序」。向导会选择扩展目录。如果选择框仍打开，从向导复制扩展目录，粘贴到「文件夹」框并确认。[Chrome 本地扩展安装说明](https://developer.chrome.com/docs/extensions/get-started/tutorial/hello-world#load-unpacked)
3. 等待「已连接 Chrome，书签同步完成」。已安装时，点「已安装，直接连接」即可重连。

**Firefox 首次连接**

1. 点「连接 Firefox」，再点「复制地址并打开 Firefox」。需要时在地址栏粘贴 `about:debugging#/runtime/this-firefox` 并回车。
2. 在「此 Firefox」点「临时加载附加组件」。向导会选择随附扩展的 `manifest.json`。若选择框仍打开，点「复制清单路径」，粘贴到「文件名」并点「打开」。
3. 等待「已连接 Firefox，书签同步完成」。扩展仍在运行时，可用「已安装，直接连接」等待上次配对的配置自动同步。要立即同步或选择另一配置，可在该配置的 PBsync 扩展中点「立即同步」。重启 Firefox 后需重复临时加载步骤。[Mozilla 临时安装说明](https://extensionworkshop.com/documentation/develop/temporary-installation-in-firefox/)

扩展会保存首次合并前的浏览器书签快照，再合并双方书签。邀请有效期为十分钟，过期可在向导内重新连接。提前关闭向导会结束本轮邀请。

后续通过书签事件和定时任务同步。PBsync 运行且收藏夹已解锁时可后台同步。各浏览器独立授权，无需复制扩展 ID 或配对密钥。

插件弹窗可手动查询、填充及保存当前 HTTPS 网站的账号。勾选「本次解锁期间在此网站自动填充所选账号」后，插件会请求该主机权限，仅在活动页面的来源和表单提交目标匹配时填充。锁定或切换保险库后须重新授权。
