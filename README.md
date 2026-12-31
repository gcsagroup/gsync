# Gsync

个人收藏夹与保险库的跨平台开发项目，包含 macOS、iOS、Android 和 Windows 客户端，以及数据核心、浏览器扩展和本地验证服务。产品范围与原始验收标准见 [文档导航](docs/README.md)。

**当前开发版本为 Ver 5.5。** 四个平台均可批量检查收藏网址并离线保存网页。Apple 客户端使用 Swift／SwiftUI，Android 使用 Java 和原生界面，Windows 使用 Qt C++ 和 Qt Quick FluentWinUI3 界面。构建入口见 [Android 构建说明](apps/Portable/README.md)和 [Windows 构建说明](apps/Windows/README.md)。

在统一保险库重构分支上，Windows 和 Android 可在同一个本地加密文件中管理收藏和密码，也可直接读写 WebDAV 远端保险库。macOS 和 iOS 的应用入口仍使用原存储实现。[重构方案与验收范围](docs/19-unified-vault-refactor.md)

Android 底部导航包含收藏夹、密码库、同步和 [AI 助手](apps/Portable/README.md#ai-助手)。助手支持对话，在用户确认范围后阅读收藏，分类建议需要勾选确认才会应用。

收藏夹支持目录浏览、移动与排序，密码库提供搜索及条目管理。Android 指纹和 iOS Face ID 已通过模拟器的拒绝、取消、后台锁定及重启后解锁检查。Mac 已使用不依赖开发者账号的 Secure Enclave 方案，通过收藏夹和密码库的真实指纹启用、锁定后解锁，以及 App 重启后仅用指纹解锁与内容回读，见 [Mac 指纹续验记录](reports/2026-11-19-mac-secure-enclave.md)。Windows 11 已核对远程会话中的主密码回退、锁定通知和取消编辑，Hello 成功解锁待交互桌面验收。各平台结果见 [四端生物识别验收记录](reports/2026-11-18-biometric-unlock.md)。此前的 iPhone 流程见 [模拟器验收记录](reports/2026-11-17-iphone-simulator.md)，浏览器实测见 [修复验收记录](reports/2026-11-10-sync-repair.md)。

## 收藏夹网页工具

解锁收藏夹后，Mac 在「…」、iOS 在导入导出菜单、Android 在「空间操作」里选择「网页工具」，也可在单条网址的菜单直接使用。Windows 可直接点击「网页工具」。勾选任意网址或全选，一批最多同时处理 4 个网址。每个网址单独显示结果，404、410 标为失效，登录限制、限流、服务器错误和网络超时分别提示。检测保留原收藏。

- **HTML** 将能取得的样式表、字体、背景和图片嵌入单个文件，离线打开即可阅读。原文链接可在联网时继续访问。
- **PDF** 按网页排版分页，保留可取得的配色和图片。Android 导出的网页正文可在 PDF 阅读器里搜索、长按选中和复制。Mac 和 iOS 使用 WebKit，Android 使用系统 WebView，Windows 使用本机的 Microsoft Edge 或 Google Chrome。
- **Markdown** 保留正文标题、表格、带缩进的代码块、链接和图片。移动文档时应一起带上同一批次的 `images-…` 图片目录。

如果正文已保存但缺了图片等资源，可以在该网页的导出结果中展开缺失明细，查看资源名称、完整网址和失败原因，例如 `HTTP 404 · 资源不存在`。同一网址在一份导出中只计一次。HTML 和 PDF 按实际排版统计缺失的样式资源，Markdown 统计正文引用的图片。无法核对样式时会单独提示「未能核对样式资源」。

每个网页主文档上限为 2 MiB，外部资源每项最多 6 MiB，累计最多 32 MiB。登录后可见的页面、脚本动态生成的内容和交互控件可能无法完整归档。Apple 和 Android 遵循系统对明文 HTTP 的限制。

Mac、iOS 和 Windows 在所选目录中为每批另建文件夹。Android 使用系统文件选择器，多个文件或带配图的 Markdown 打包成 ZIP。实测详情见[四端离线导出记录](reports/2026-12-01-offline-page-export.md)和[网址检测与批处理记录](reports/2026-12-01-bookmark-web-tools.md)。

## 本机运行

Apple 源码构建需要 Xcode、Swift、XcodeGen、Python 3 与 Node.js。Apple 核心使用系统 CryptoKit、CommonCrypto、Security、LocalAuthentication 和 AuthenticationServices，Safari 书签 ZIP 使用 ZIPFoundation 0.9.20。Mac 文件连接器随构建打包，使用时可直接处理 1PUX 与 KDBX 文件。

```sh
python3 -m venv build/f14-pack-env
build/f14-pack-env/bin/python -m pip install -r tools/connectors/requirements-build.txt
python3 scripts/build.py mac
python3 scripts/package-mac.py
open "build/PB Sync.app" --args --profile "$PWD/build/acceptance"
```

每次构建会递增 `BUILD_NUMBER`；Mac App 固定输出到 `build/PB Sync.app`。默认本机临时签名，用于开发界面与数据流程；系统凭据提供器的真实使用仍需正确开发团队、共享容器授权与真机验收。不要向开发候选放入真实密码。

```sh
python3 scripts/build.py ios
python3 scripts/build.py cli
```

iPhone 模拟器包位于 `build/apple/Build/Products/Debug-iphonesimulator/PB Sync.app`；模拟器包不是可直接安装到真机的分发包。Apple 工程定义位于 `apps/Apple/project.yml`，由构建脚本统一生成。

## 生物识别解锁

- Android 在「同步」的「解锁与安全」里按本地库位置开启强生物识别，同一库的收藏夹和密码库共用解锁状态。iOS 和 Mac 在本机副本的主密码解锁界面分别为收藏夹和密码库开启生物识别，iOS 使用 Face ID 或 Touch ID，Mac 使用 Touch ID。
- Mac 使用 CryptoKit 的 Secure Enclave 硬件密钥保护本机解锁密钥，不要求开发者账号或描述文件。资料目录下的 `device-unlock/` 仅保存硬件封装数据与密文，目录权限为 0700，文件为 0600，并排除系统备份；记录绑定本机资料路径。新设备、硬件不可用或记录失效时可用主密码打开资料，随后重新启用 Touch ID。iOS 继续使用受保护钥匙串。
- Windows 11 可为每个本地保险库单独启用 Windows Hello。退出后会记住当前 Windows 账号对此库的授权，再次解锁仍需验证指纹、人脸或 Hello PIN。
- 初次连接、新设备和恢复加密备份仍需要主密码或恢复密钥。
- Android 切到后台时锁定当前空间并关闭敏感编辑窗口。Apple 两端每次解锁独立发起系统验证，支持取消。Windows 在收到系统锁定、会话断开或睡眠通知时锁定空间。锁定前尚未完成的解锁结果会失效。

## 统一测试

各批修复及验证范围见以下记录。

- [第 1–10 轮，浏览器书签同步](reports/browser-bookmark-sync.md)
- [第 11–20 轮，跨平台附件、服务和导入工具](reports/project-wide-regression.md)
- [第 21–30 轮，助手、远端索引、网页导出和书签合并](reports/project-regression-3.md)
- [第 31–40 轮，协议边界、首次同步、桌面配置、登录导入和构建验收](reports/project-regression-4.md)
- [第 41–50 轮，直连索引、移动端取消与授权、共享目录、离线网页、修订历史和构建依赖](reports/project-regression-5.md)
- [第 51–60 轮，构建工具链、同步历史与回执、PDF 分页、助手上下文、书签恢复和来源合并](reports/project-regression-6.md)
- [第 61–70 轮，连接器打包、附件草稿、直连会话、同步回执、网卡选择、目录排序和文件授权](reports/project-regression-7.md)
- [第 71–80 轮，构建工具、三端网页归档、模型选择、站点匹配、自动保存与助手阅读](reports/project-regression-8.md)
- [第 81–90 轮，本机通信、PDF 字体、网页打包、附件翻页、书签调度、WebDAV 目录和收藏移动](reports/project-regression-9.md)
- [第 91–100 轮，PDF 回读、保险库文件操作、跨端列表、直连同步、网页导出与助手缓存](reports/project-regression-10.md)
- [第 101–110 轮，同步压测、PDF 写入、附件缩放、扩展确认、目录索引、模型地址与 Safari 交换](reports/project-regression-11.md)

```sh
python3 -m venv .venv
.venv/bin/python -m pip install -r tools/connectors/requirements-lock.txt
python3 scripts/make-fixtures.py
python3 scripts/package-extension.py
python3 scripts/validate.py
```

测试仅使用合成数据，统一运行密码学、合并、恢复、存储、外部格式、扩展和服务测试，并保存日志。实际 Mac 操作与桌面浏览器接入见专项报告，Safari 导入、iPhone 真机、真实 NAS 和外部测试账号仍需分别留证；自动化通过不能替代这些结果。

## Windows 浏览器书签接入

Windows 解锁保险库后可配对 Edge、Chrome 或 Firefox，插件也可选择「连接服务器」直接打开远程保险库。向导会逐步引导安装随附扩展，并在浏览器完成书签同步后显示结果。已启用扩展的配置可直接重连。Firefox 重启后需重新临时加载扩展。[三个浏览器的安装步骤](apps/Windows/README.md#连接-edgechrome-或-firefox-收藏夹)

## Mac 书签接入

仅书签扩展 2.1.5 自动协调写回，并携带上次确认的字段，避免排序变更覆盖另一端的新标题或 App 内备注；旧扩展的变更请求会提示升级。对于经实测的浏览器版本、单一且可核对的配置、已有纯网址目录，原生通道可在现有网址前插入或修改标题。删除直接由浏览器书签接口执行，整目录先删子项再删父项；移动、末尾追加、空目录、文件夹操作、混排和无法确认的配置也自动使用扩展。原生写入回执不确定时先核对实际书签；原生新增结果未能唯一识别时暂缓这一轮，避免重复创建。[Edge 和 Aegis 的逐项测试及 iPhone 方案](docs/02-compatibility-and-feasibility.md#edge-和-aegis-自动选路)

在「同步与连接」中仅选择收藏夹，启用「Mac 解锁期间允许此收藏夹后台同步」后生成配对密钥。每个配置首次确认合并后，扩展自动传播本地变动并定期拉取。Mac 会话锁定、睡眠、手动锁库或退出 PB Sync 后暂停。

本次已恢复日常资料及 Chrome、Firefox 的原配对，实测自动新增、标题修改和删除；结束时原有 332 条书签、目录及顺序与备份一致。Firefox 当前使用临时加载，退出浏览器后需要重新加载。独立 `--profile` 启动会明确标注资料隔离；“仅保存在本机”表示尚未设置设备间同步位置，与本机浏览器同步分别显示。过程与能力缺口见 [日常来源恢复记录](reports/2026-11-19-real-source-sync.md)。

在「同步与连接」为已解锁的收藏夹开启「Safari 文件后台交换」，可从固定输入目录合并书签并写出 Safari ZIP。普通配置使用 `~/PBsync-书签交换/<收藏夹标识>/`，独立 `--profile` 使用该资料下的 `书签交换/`。来源依次查找 `待导入/Safari-收藏夹.zip`、`Safari-收藏夹.html`、`Bookmarks.html`，输出放入 `已导出/`。后台失败显示状态，手动检查文件可选择并记住替代路径。旧文件不会重复导入，文件缺项不触发删除，内容相同的输出不会重复写入。覆盖旧输出前保留历史副本。App 运行且收藏夹解锁时处理，锁屏、手动锁定或退出时暂停。**Safari 导入仍由 Safari 端完成。**

## 扩展

书签预览只统计可同步的收藏。批量写入中断时，扩展会保留已写入书签的编号，重试时复用。若提示「书签映射未保存」，请先核对浏览器中已经新增的收藏。直连服务器时，未提交的编号只保留在当前解锁会话中。详见[浏览器书签同步回归记录](reports/browser-bookmark-sync.md)。

当前打包版本为 2.1.6。两种 Firefox 包均通过 Mozilla 官方检查，最低版本为 142；ZIP 包内含 MIT 许可及独立的版本、权限和 SHA-256 回执。Firefox 常驻安装仍需 AMO 签名，当前包未签名，不能替代临时加载。具体步骤见 [Firefox 签名准备](distribution/FIREFOX.md)。

`build/extensions/chromium` 用于 Chrome／Edge／Aegis 的开发者加载；Firefox 包位于 `build/extensions/firefox`。仅书签版位于 `build/extensions/chromium-bookmarks` 与 `build/extensions/firefox-bookmarks`。每种浏览器都需要单独验收。

```sh
python3 scripts/install-native-host.py --browser chrome --extension-id 扩展ID --profile "$PWD/build/acceptance"
```

为 Chromium 系浏览器添加 `--bookmark-profile` 并指定实际日常配置目录，可启用原生书签写入候选。宿主只读取该目录的书签和配置标识来核对目标，数据变更由浏览器自身执行。省略此参数时使用扩展写入。该命令只在你明确指定浏览器后安装本机通信清单。已有不同清单会拒绝覆盖。Aegis 需明确 `--manifest-dir`，脚本不猜测或修改另一个项目。配对密钥在 App 的“同步与连接”中生成，粘贴到扩展设置。消息在扩展与 App 之间进行认证加密；默认填充需要 App 确认。

## 外部来源

`tools/connectors/connector.py` 处理合成或用户主动提供的 1PUX／KDBX，以及明确授权的 1Password CLI 保险库。秘密使用受控环境或交互输入，不放到命令参数中。连接器输出可能包含明文，请通过受控管道交给 `pbsync import --format connector`，或使用权限为 0600 的临时文件并按明确生命周期处理。

导入 1PUX 时，每个条目最多保留 100 个附件，单个附件上限为 10 MiB。所选保险库的附件按引用次数累计，展开后合计最多 128 MiB。缺失或超限时会中止导入，同名但引用不同的附件分别保留。

KDBX 仅生成加密候选，重新打开后核对修改内容、未知字段与附件。回读失败会清理本次候选，保留原文件和已有候选。候选附带来源 SHA-256 和生成期间来源是否变化的状态，需在来源客户端核对与合并。连接器拒绝通过 `--apply` 覆盖原文件。1Password CLI 在缺少经验证的原子版本条件时也会拒绝自动覆盖。

本机临时签名构建升级后，旧来源的登录钥匙串访问可能需要重新授权。连接页仍可浏览，授权入口位于「连接来源」中的「恢复来源钥匙串授权」。

合成 KDBX 已通过 App 自动新增、更新、来源失联恢复、候选回读，以及锁定和同一构建重启后的读取恢复检查。暂时缺少来源文件不再永久关闭连接；文件恢复后自动重试，授权失败仍暂停等待处理。KDBX 回收站及其子目录不作为活动条目导入；来源缺少条目仍只报告缺失，不自动删除 App 中的数据。结果和升级授权边界见 [来源续验记录](reports/2026-11-20-source-read-and-firefox.md)。

## 本地云与 WebDAV

Windows 上双击 `build/windows-qt/app/Gsync-Server.exe`，在窗体中选择数据目录、填写账号和密码，点击「启动服务」即可取得客户端连接地址。[Windows 同步服务与构建说明](apps/Windows/README.md#windows-同步服务窗体)

`services/local/server.py` 只监听 `127.0.0.1`，不打开公网端口。凭据从项目之外或 `build` 中的专用测试秘密文件读取，数据根目录只保存密文对象。文件夹本身不提供跨设备传输；需要用户选择可在设备间传输的目录提供器。

## 许可证与发布

Ver 5.5 提供 Apple Silicon Mac 安装镜像、iOS 模拟器 App、Android 签名 APK 和 Windows x64 可执行文件。各包适用环境和 SHA-256 校验清单见 [GitHub 预发布下载页](https://github.com/gcsagroup/gsync/releases/tag/v5.5)。

项目自有代码采用 [MIT 许可证](LICENSE)，源码托管于 [gcsagroup/gsync](https://github.com/gcsagroup/gsync)。第三方依赖遵循各自的许可证。桌面可选 `pykeepass` 使用 GPL-3.0，相关依赖及分发影响见 [依赖说明](docs/11-engineering-and-dependencies.md)。各端安装包与商店分发的状态以相应构建和验收记录为准。
