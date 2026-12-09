# Gsync Windows

Windows x64 客户端使用 C++ 和 Win32。编译器的 C++ 标准库与线程库静态链接，发布物是一个 `PBsync.exe`。程序使用 Windows 自带的 WinHTTP、CNG、系统控件和 Universal CRT API，用户可以直接启动 EXE。收藏夹导出 PDF 时会调用已安装的 Microsoft Edge 或 Google Chrome，在单独的临时浏览器配置中排版离线网页。

同一 Windows 登录会话只打开一个 Gsync 客户端。再次双击 EXE 或启动改名后的副本，都会唤起已有窗口。窗口已最小化时会还原，正在编辑或解锁时会回到当前弹窗并保留输入。WebDAV 服务可以同时运行，浏览器扩展也能独立启动所需的后台宿主。

主窗口采用无边框布局，普通窗口用细线标出边缘，最大化时内容铺满工作区。拖动侧栏锁标识或顶部空白区可以移动窗口，双击可最大化或还原，拖动边缘可调整大小。侧栏、收藏目录和条目列表都用实心图标标识选中项，其余图标使用线框。锁定和首次连接页使用覆盖整个窗口的浅绿色渐变，中央大锁下方可解锁、连接 WebDAV 或打开加密备份。

主窗口、弹窗和 WebDAV 窗体的标签、标题和按钮共用微软雅黑 UI。字段标签和状态说明使用 15 逻辑像素，正文和按钮使用 16 逻辑像素。标题、列表、勾选项和按钮文字按窗口当前 DPI 绘制字形轮廓。原生输入框、下拉选项和报告树优先使用系统已安装的 Noto Sans SC，依次回退到等线和微软雅黑 UI，并采用灰阶平滑。

收藏夹页首可搜索、新增和锁定，Windows Hello 位于左侧栏底部。内容面板显示当前目录和条目数，网址位于收藏名称下方。蓝色书签与琥珀色文件夹区分两类条目。鼠标点选导航和列表时只显示选中底色与实心图标，使用 Tab 或方向键时另有短竖标提示焦点。

双击内容列表中的目录可直接进入。单击会立即选中目录，底部操作按钮在系统双击间隔结束后显示。使用方向键选中目录时，操作按钮立即可用。

左侧收藏目录默认展开。有子目录的行会显示箭头，点箭头或双击目录名称可收起、展开该分支，单击名称可查看内容。焦点在目录栏时，按 ← 收起或返回父目录，按 → 展开或进入第一个子目录。折叠状态保留到本次锁定，从搜索结果打开目录会展开其所在路径。

开关、圆角按钮、卡片、输入框外框、状态点和目录图标使用 Windows 自带的 GDI+ 抗锯齿绘制，窗口标识按显示大小选取图层。切换标签时，页面立即切换，绿色选中背景在侧栏滑到新标签。连续点选时从当前位置转向，关闭 Windows 动画后直接定位。在收藏夹和密码库的首次连接页之间切换时，共用的操作按钮保留原位。

「同步与连接」将收藏夹和密码库分开显示，每个空间都有自己的连接状态和同步操作。页首开关控制定时同步，浏览器收藏夹的配对操作在下方独立显示。窗口变窄时，两个空间改为上下排列。

主窗口和 WebDAV 窗体在顶部窗口控制区下方预留 16 个逻辑像素。打开和取消解锁框或 Windows Hello 主密码确认框时，焦点由弹窗接管，背景保持原有亮度。编辑、删除确认和提示框打开时，宿主窗口会变暗。弹窗共用浅绿色标题区、独立轮廓和底部操作区，可用回车确认、Esc 取消。

收藏夹和密码库分别启用 Windows Hello。点侧栏的「启用」，先输入当前库的主密码，再在 Windows 安全窗口完成本人验证。启用后点应用内的「锁定」，即可用 Windows Hello 再次打开该库。授权保留到退出 Gsync，取消系统验证时仍可使用主密码。

新增、编辑以及移到回收站的确认框共用无边框窗口。打开前按主窗口中心和屏幕工作区确定位置。拖动标题可以移动窗口，点右上角关闭或按 Esc 可以取消。在删除确认框选择「移到回收站」后，仍可从回收站恢复收藏或密码。

解锁收藏夹后，点「网页工具…」可批量检测网址或导出 HTML、PDF、Markdown。每批保存在所选目录的新文件夹中。如有资源缺失，在结果窗口的「缺失资源明细」中展开对应网页，即可看到名称、完整网址和失败原因。[网页工具使用说明](../../README.md#收藏夹网页工具)

收藏目录以「收藏夹栏」和「其他收藏夹」为顶层。旧库中直接放在顶层的收藏和目录迁入「收藏夹栏」，已经归类的内容保留原目录。示例中的「中文目录 1」至「中文目录 5」都在收藏夹栏下。Firefox 的「书签工具栏」与该栏对应，「书签菜单」和「移动设备书签」各自保留层级。在没有相应系统目录的浏览器里，这两个目录有内容时会出现在「其他收藏夹」下。

在「网页工具…」选择「AI 整理」，可处理勾选的收藏、当前目录及子目录或整个收藏夹。选择「API 兼容格式」后确认 API 地址、模型和密钥，点「读取全文」。解锁收藏夹后，也可以在「同步与连接」的「AI 模型与 API」中单独设置。OpenAI、Claude、Gemini 和 Grok 各自保留本机配置，旧版的兼容服务地址、模型和密钥会保留在 OpenAI 格式下。可填服务根地址、带版本的前缀或完整接口，例如本机的 `http://127.0.0.1:8000/v1`。点「获取模型」后从列表选择，或直接输入模型名。Gemini 列表只显示可生成内容的模型。模型设置使用 Windows 数据保护服务和当前收藏夹派生的独立密钥加密，保存在本机用户目录。页面或分段读取不完整时，收藏会显示「待补读」和原因。打开收藏的编辑窗口即可查看摘要及要点。

读完所有正文和分页后，AI 用自己的话写出单篇结论和要点，每条都附上原文。文件夹归纳分开显示共同点和结论差异，引用注明材料编号和收藏标题。对照两篇的主结论时，每篇自身的适用条件会随结论一起展示。模型会再核对每条结论与分类依据，检查比较方向、来源和适用范围。未通过核对的结果可重新整理。旧版结果需重新阅读全文，才能用于本版归纳和移动。

整理完成后可查看每篇的分类依据，修改目标目录，或查看本次归纳并定位来源收藏。选「勾选并应用分类建议」后，在移动清单里确认要应用的条目。移动前会再次核对收藏与所选目录的版本。

## 构建和验收

在仓库根目录运行，构建机需要 MinGW-w64 x64 工具链和 Python 3。原生 Windows 构建需把工具链的 `bin` 目录加入 PATH。

```sh
python3 -B scripts/build-windows.py --tests
```

输出路径为 `build/windows/PBsync.exe`，构建号沿用仓库版本登记。编译用 JSON 头文件版本和摘要固定，MIT 许可作为资源随 EXE 保存。`build/windows/imports.txt` 记录 DLL 导入检查。交叉编译输出需在 Windows x64 上实测。

测试选项还会生成 `VaultCheck.exe`、`WindowCheck.exe`、`BookmarkWebCheck.exe`、`BookmarkAICheck.exe` 和 `WebDavAddressCheck.exe`，都位于 `build/windows`。`WindowCheck.exe` 可在无桌面会话中绘制截图。`BookmarkWebCheck.exe` 使用测试网页验证并发检测、三种格式导出和 PDF 回读。`BookmarkAICheck.exe` 可配合仓库的 `Tests/bookmark_ai_fixture.py` 和独立合成收藏夹验证全文、归纳、移动及重开后的回读。`tests/ui-check.ps1` 驱动 Windows 实际控件，`tests/fixture-dav.ps1` 在回环地址提供隔离样本服务。`PBsync.exe` 可单独复制和启动。

在 Windows 上安装 Python 的 `cryptography` 依赖后，运行 `python -B apps/Windows/tests/silent_sync_check.py` 可用临时保险库检查解锁框打开和取消时的背景亮度、主密码与恢复密钥解锁、其他弹窗的遮罩，以及页面重绘、增删动画、搜索、窗口定位和同步期间的编辑。

`python -B apps/Windows/tests/bookmark_folder_tree_check.py` 使用三级合成目录验证侧栏折叠、键盘导航、搜索定位和重新解锁后的状态。

在 Windows 交互桌面退出已有客户端后，运行 `apps\Windows\tests\hello-ui-check.ps1 -Executable build\windows\PBsync.exe -Fixture <合成样本目录>` 可验证两个空间提交正确主密码后的行为。样本目录应提供 `bookmarks/space.pbsync`、`vault/space.pbsync` 及对应的 `bookmark-master`、`vault-master`。脚本用临时副本打开保险库，记录是否观察到系统验证窗口，并取消仍在等待的测试请求。加 `-VerifyEnrollment` 时，由本人在 Windows 安全窗口为临时收藏库完成验证，脚本随后检查锁定页上的 Hello 解锁入口。

使用 `--tests` 构建后，运行 `build/windows/ControlRenderCheck.exe` 可检查 100%、125%、150%、200% 缩放下的解锁标签、恢复密钥复选框、原生输入文字、按钮、列表省略与裁剪、多行提示和侧栏动画。测试还会用含表情的书签标题核对缺字回退。

运行 `python -B apps/Windows/tests/client_instance_check.py` 可用临时数据验证并发启动、最小化还原、保留弹窗输入和异常退出后的重新启动。可传入客户端 EXE 路径，并用 `--legacy` 指定旧版来验证升级时的窗口唤起。

### Windows WebDAV 服务窗体

浏览器测试可使用已有示例文件的 `build/webdav-demo` 作为数据目录。启动服务后，在窗体复制的收藏夹地址末尾加上 `space.pbsync`，在浏览器登录框输入 WebDAV 用户名和密码，即可下载加密文件。

双击 `build/windows/PBsync-WebDAV.exe`，在同一个窗体内选择监听地址，填写端口、目录、用户名和密码。默认使用 HTTP，需要 TLS 时勾选「启用 HTTPS」，然后点「启动服务」。把窗体显示的收藏夹地址或密码库地址复制到 Gsync 客户端的「同步与连接」，填写相同的 WebDAV 凭据。库的主密码仍由客户端用于解密。

窗体与 Gsync 共用浅绿色渐变、标题栏和普通窗口的细边线。拖动顶部空白区可移动窗口，双击可最大化或还原，拖动边缘可调整大小。「服务设置」和「客户端连接地址」在普通宽度下纵向排列，宽窗口并排显示。可编辑参数使用白色输入框，点击框内即可输入。收藏夹地址和密码库地址各占一行，服务运行时点行尾的复制图标即可复制完整地址。

默认使用 HTTP，监听地址按可用的有线网卡、Wi-Fi、其他网卡依次选择。没有可用的网卡地址时回退到 `127.0.0.1`，也可以手动选择回环地址，本机 HTTP 默认端口为 49176。所有模式都可以在启动前填写 1 至 65535 的端口，服务停止后可以再次修改。切换 HTTPS 会保留仍可用的已选地址，并恢复该模式在本次会话填写的端口。新目录会自动建立 `bookmarks` 和 `vault` 两个子目录，也可直接选择已有的 `build/webdav-demo`。密码仅在本次进程中使用。

用户名框使用英文直输，支持英文字母、数字、空格和半角符号。含中文或全角字符的粘贴会整段拒绝，并保留原用户名和选区。WebDAV Basic 认证的用户名不能包含冒号。启动时如有参数需要修正，光标移到对应字段，字段标签旁显示具体原因。填对用户名、密码或端口后，提示自动消失。

标题右侧显示服务状态。「运行中」旁的绿点带有呼吸光环，关闭 Windows 动画后显示静态绿点。设置区按需显示错误原因。停止时按钮显示「启动服务」，运行时同一按钮显示「停止服务」，正在停止时暂时禁用。关闭或最小化窗口会收起到系统托盘，动画暂停，当前服务继续运行。托盘中的绿色播放图标表示运行中，灰色方块表示已停止。点击图标可打开窗口，右键可启停服务、复制两个库的连接地址或退出程序。选择「退出程序」会停止监听并移除图标。

同一 Windows 登录会话只运行一个 WebDAV 实例。再次双击 EXE 会唤起已有窗口，包括收在托盘中的窗口。无窗口测试命令也共用实例锁，运行该命令前应先退出已有实例。

虚拟机访问时选择宿主机网卡地址。勾选 HTTPS 后默认端口为 49177，需要为所选端口配置下节所述的 HTTP.sys 证书绑定和客户端信任。取消勾选并选择私网地址时，局域网 HTTP 默认端口为 49178。监听权限和防火墙须允许所选地址及端口。

WebDAV 窗体和服务均由 C++ / Win32 实现，复用 Gsync 的标题栏、字体、配色与 MinGW-w64 构建。运行 `python -B scripts/build-windows.py` 可同时生成两个独立 EXE。服务在本进程调用 Windows HTTP Server API，运行时无需 PowerShell、.NET 或 Python。

构建后运行 `python -B apps/Windows/tests/webdav_window_check.py`，使用临时目录和回环端口验证窗体、托盘菜单、认证读写和上传中断后的重试。加 `--lan` 可用临时凭据在本机私网网卡上验证自定义端口。加 `--screenshot <PNG 路径>` 可保存初始窗体并检查输入框样式和运行状态动画。`WebDavAddressCheck.exe` 可离线验证多网卡优先级和回环回退。下节的 PowerShell 脚本仅为已有命令提供兼容入口，通过匿名管道传入测试配置，使用同一个原生服务。

运行 `python -B apps/Windows/tests/webdav_clipboard_check.py` 可验证并发启动、实例退出后的恢复，以及两个复制图标的实际剪贴板内容。该测试使用独立窗口站和临时数据目录，保留用户原有的剪贴板。

### 从虚拟机测试 WebDAV

实体机和虚拟机使用同一个 `build/windows/PBsync.exe`。测试服务的 `-Seed` 目录下应分别有 `bookmarks/space.pbsync` 和 `vault/space.pbsync`，两份文件对应不同的示例库。

在宿主机为测试端口配置 HTTP.sys 服务器证书绑定，证书的主题备用名称须包含虚拟机实际访问的宿主机 IP。将公钥证书或签发它的测试根证书导入测试虚拟机的受信任根证书存储，并为虚拟机所在网段放行该 TCP 端口。用运行服务的 Windows 用户执行以下命令，目录和端口应与测试环境一致。

```powershell
# 首次运行时为虚拟机设置独立的 WebDAV 凭据，凭据文件由当前 Windows 用户加密保存。
Get-Credential | Export-Clixml -LiteralPath .\build\webdav-demo\vm-credential.xml
.\apps\Windows\tests\fixture-dav.ps1 -Seed (Resolve-Path .\build\webdav-demo) -Port 49177 -HttpsCredentialFile .\build\webdav-demo\vm-credential.xml
```

虚拟机的「同步与连接」页分别填写 `https://宿主机IP:49177/dav/bookmarks/` 或 `https://宿主机IP:49177/dav/vault/`。WebDAV 凭据用于访问服务，库的主密码用于解密对应示例。

**局域网 HTTP 测试**以下示例使用默认端口 `49178`。若修改端口，在客户端复制窗体给出的完整地址。支持 `10.0.0.0/8`、`172.16.0.0/12` 和 `192.168.0.0/16` 的私网 IPv4 地址。

在宿主机为明文测试单独导出示例凭据，并在隔离的测试网段放行 TCP 49178。HTTP 会以明文传输 WebDAV 凭据，只使用测试账号和示例库。

```powershell
# 首次运行时使用专用于 HTTP 测试的账号和密码。
Get-Credential | Export-Clixml -LiteralPath .\build\webdav-demo\vm-http-credential.xml
.\apps\Windows\tests\fixture-dav.ps1 -Seed (Resolve-Path .\build\webdav-demo) -Port 49178 -VmHttpCredentialFile .\build\webdav-demo\vm-http-credential.xml
```

将 `PBsync.exe` 复制到虚拟机，分别填写 `http://宿主机IP:49178/dav/bookmarks/` 或 `http://宿主机IP:49178/dav/vault/`。

## 数据与同步

收藏夹和密码库在后台静默同步。无变化时保留当前页面、选择和滚动位置。当前目录或搜索结果有新增、删除时，仅变动行移入或移出；关闭 Windows 动画后直接显示最终结果。同步错误显示在对应空间的状态栏。

收藏夹、密码库和同步状态各有独立页面。客户端支持原 PBsync v1 备份、主密码、恢复密钥和 WebDAV 版本文件。保险库与设备标识位于 `%LOCALAPPDATA%\PBsync`。旧备份可直接打开，同一路径已有副本时恢复操作会提示保留当前副本。

解锁并连接后，已连接空间会轮流定时同步，保存修改后也会尝试上传。重开应用后需要再次解锁和连接。WebDAV 默认使用 HTTPS，HTTP 可用于本机回环和上述局域网测试地址。浏览器、KeePass 和 1Password 来源适配需按各来源单独验收。

## 连接 Edge、Chrome 或 Firefox 收藏夹

浏览器和 Gsync 须运行在同一套 Windows 的同一用户账户下。解锁收藏夹，在「同步与连接」中选择要连接的浏览器。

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
3. 等待「已连接 Firefox，书签同步完成」。扩展仍在运行时，可用「已安装，直接连接」等待上次配对的配置自动同步。要立即同步或选择另一配置，可在该配置的 Gsync 扩展中点「立即同步」。重启 Firefox 后需重复临时加载步骤。[Mozilla 临时安装说明](https://extensionworkshop.com/documentation/develop/temporary-installation-in-firefox/)

扩展会保存首次合并前的浏览器书签快照，再合并双方书签。邀请有效期为十分钟，过期可在向导内重新连接。提前关闭向导会结束本轮邀请。

后续通过书签事件和定时任务同步。Gsync 运行且收藏夹已解锁时可后台同步。各浏览器独立授权，无需复制扩展 ID 或配对密钥。
