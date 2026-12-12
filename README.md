# Gsync

个人收藏夹与保险库的跨平台开发项目，包含 macOS、iOS、Android 和 Windows 客户端，以及数据核心、浏览器扩展和本地验证服务。产品范围与原始验收标准见 [文档导航](docs/README.md)。

**当前开发版本为 Ver 6.2。** 四个平台均可批量检查收藏网址并离线保存网页。Apple 客户端使用 Swift／SwiftUI，Android 使用 Java 和原生界面，Windows 使用 C++／Win32，编译器运行库静态链接。构建入口见 [Android 构建说明](apps/Portable/README.md)和 [Windows 构建说明](apps/Windows/README.md)。

macOS、iOS、Android 和 Windows 均提供统一保险库。新建或打开本地加密文件后，一次解锁即可管理收藏和密码。也可连接已有的 WebDAV 保险库，按需读取内容。旧版独立空间与统一保险库使用不同格式，升级时不会自动转换旧数据。[保险库格式、打开方式与验收范围](docs/19-unified-vault-refactor.md)

收藏夹支持目录浏览、移动与排序，密码库提供搜索及条目管理。Android 指纹和 iOS Face ID 已通过模拟器的拒绝、取消、后台锁定及重启后解锁检查。Mac 已使用不依赖开发者账号的 Secure Enclave 方案，通过收藏夹和密码库的真实指纹启用、锁定后解锁，以及 App 重启后仅用指纹解锁与内容回读，见 [Mac 指纹续验记录](reports/2026-11-19-mac-secure-enclave.md)。Windows 11 已核对远程会话中的主密码回退、锁定通知和取消编辑，Hello 成功解锁待交互桌面验收。各平台结果见 [四端生物识别验收记录](reports/2026-11-18-biometric-unlock.md)。此前的 iPhone 流程见 [模拟器验收记录](reports/2026-11-17-iphone-simulator.md)，浏览器实测见 [修复验收记录](reports/2026-11-10-sync-repair.md)。

## 收藏夹网页工具

解锁收藏夹后，Mac 在「…」、iOS 在导入导出菜单、Android 在「空间操作」里选择「网页工具」。Windows 可直接点击「网页工具」。勾选任意网址或全选，一批最多同时处理 4 个网址。每个网址单独显示结果，404、410 标为失效，登录限制、限流、服务器错误和网络超时分别提示。检测保留原收藏。

- **HTML** 将能取得的样式表、字体、背景和图片嵌入单个文件，离线打开即可阅读。原文链接可在联网时继续访问。
- **PDF** 按网页排版分页，保留可取得的配色和图片。Android 导出的网页正文可在 PDF 阅读器里搜索、长按选中和复制。Mac 和 iOS 使用 WebKit，Android 使用系统 WebView，Windows 使用本机的 Microsoft Edge 或 Google Chrome。
- **Markdown** 保留正文标题、表格、带缩进的代码块、链接和图片。移动文档时应一起带上同一批次的 `images-…` 图片目录。

如果正文已保存但缺了图片等资源，可以在该网页的导出结果中展开缺失明细，查看资源名称、完整网址和失败原因，例如 `HTTP 404 · 资源不存在`。同一网址在一份导出中只计一次。HTML 和 PDF 按实际排版统计缺失的样式资源，Markdown 统计正文引用的图片。无法核对样式时会单独提示「未能核对样式资源」。

每个网页主文档上限为 2 MiB，外部资源每项最多 6 MiB，累计最多 32 MiB。登录后可见的页面、脚本动态生成的内容和交互控件可能无法完整归档。Apple 和 Android 遵循系统对明文 HTTP 的限制。

Mac、iOS 和 Windows 在所选目录中为每批另建文件夹。Android 使用系统文件选择器，多个文件或带配图的 Markdown 打包成 ZIP。实测详情见[四端离线导出记录](reports/2026-12-01-offline-page-export.md)和[网址检测与批处理记录](reports/2026-12-01-bookmark-web-tools.md)。

## AI 整理收藏夹

在 Mac 和 iOS 首屏点击「旧版数据空间」，打开原有收藏夹并解锁，再点「AI 整理」。Android 可从收藏夹的「空间操作」进入，Windows 可从「网页工具…」进入。Mac 和 iOS 也可以从主设置的「AI 模型与 API」配置服务。在 API 地址上方选择「API 兼容格式」，四个选项为 OpenAI、Claude、Gemini 和 Grok。本机 Qwen 及其他 OpenAI 兼容服务选 OpenAI。可以填写服务根地址、版本前缀（例如 `http://127.0.0.1:8000/v1`）或完整接口地址。点「加载模型」从服务获取名单，也可手动填写模型。**选择后点「保存」才会用于整理**。设备分别保留各服务的配置，切回本机服务时可以继续用先前保存的模型。

Mac 和 iOS 的「测试连接」只发送一段固定示例。实际分析会把所选网页的正文发给当前模型服务，分类时还会提交候选目录名。多篇归纳使用各篇读完后保留的正文引文，核验时提交待核对的归纳句与对应原文。使用云端服务前请确认接收方。

选择一条收藏、一个文件夹或全部收藏后开始分析。程序先获取收藏里的所有网址，跟随可识别的同站文章分页，读到末页，再按顺序处理每段正文。登录墙、动态加载后才显示的内容、仅有标题、缺页、超限或不支持的文档会显示「待补读」及原因，可单独重试。目前支持 HTML 和纯文本，每页主文档最多 2 MiB，每个网址最多 16 页。

读完全部正文后，AI 用自己的话写出摘要和要点，每个判断都附有对应的原文。文件夹归纳会说明各篇共同讨论的问题、结论差异和适用范围，可按材料编号查看依据。生成的结论逐条核对后才显示。缺页或正文不完整的收藏标为「待补读」，并从分类和归纳中排除。旧版摘录可通过「阅读全文并分析」重新生成摘要。分类依据可在预览中查看，确认后才移动收藏。摘要和原文依据随加密收藏夹同步，手写备注独立保留。[四端与浏览器验收记录](reports/2026-12-06-bookmark-ai.md)

## 本机运行

Apple 源码构建需要 Xcode、Swift、XcodeGen、Python 3 与 Node.js。Apple 核心使用系统 CryptoKit、CommonCrypto、Security、LocalAuthentication 和 AuthenticationServices，Safari 书签 ZIP 使用 ZIPFoundation 0.9.20。Mac 文件连接器随构建打包，使用时可直接处理 1PUX 与 KDBX 文件。

```sh
python3 -m venv build/f14-pack-env
build/f14-pack-env/bin/python -m pip install -r tools/connectors/requirements-build.txt
python3 scripts/build.py mac
python3 scripts/package-mac.py
open "build/GCSA-PBsync.app" --args --profile "$PWD/build/acceptance"
```

每次构建会递增 `BUILD_NUMBER`；Mac App 固定输出到 `build/GCSA-PBsync.app`。默认本机临时签名，用于开发界面与数据流程；系统凭据提供器的真实使用仍需正确开发团队、共享容器授权与真机验收。不要向开发候选放入真实密码。

```sh
python3 scripts/build.py ios
python3 scripts/build.py cli
```

iPhone 模拟器包位于 `build/apple/Build/Products/Debug-iphonesimulator/PBsync.app`；模拟器包不是可直接安装到真机的分发包。Apple 工程定义位于 `apps/Apple/project.yml`，由构建脚本统一生成。

## 生物识别解锁

- Android、iOS 和 Mac 可以在本机副本的主密码解锁界面开启生物识别。Android 使用系统支持的强生物识别，iOS 使用 Face ID 或 Touch ID，Mac 使用 Touch ID。收藏夹和密码库各自开启。
- Mac 使用 CryptoKit 的 Secure Enclave 硬件密钥保护本机解锁密钥，不要求开发者账号或描述文件。资料目录下的 `device-unlock/` 仅保存硬件封装数据与密文，目录权限为 0700，文件为 0600，并排除系统备份；记录绑定本机资料路径。新设备、硬件不可用或记录失效时可用主密码打开资料，随后重新启用 Touch ID。iOS 继续使用受保护钥匙串。
- Windows 11 在解锁本机副本后提供 Windows Hello 入口。系统可以使用已配置的指纹、人脸或 Hello PIN。快速解锁只在本次程序运行中有效。
- 初次连接、新设备和恢复加密备份仍需要主密码或恢复密钥。
- Android 切到后台时锁定当前空间并关闭敏感编辑窗口。Apple 两端每次解锁独立发起系统验证，支持取消。Windows 在收到系统锁定、会话断开或睡眠通知时锁定空间。锁定前尚未完成的解锁结果会失效。

## 统一测试

```sh
python3 -m venv .venv
.venv/bin/python -m pip install -r tools/connectors/requirements-lock.txt
python3 scripts/make-fixtures.py
python3 scripts/package-extension.py
python3 scripts/validate.py
```

测试仅使用合成数据，统一运行密码学、合并、恢复、存储、外部格式、扩展和服务测试，并保存日志。实际 Mac 操作与桌面浏览器接入见专项报告，Safari 导入、iPhone 真机、真实 NAS 和外部测试账号仍需分别留证；自动化通过不能替代这些结果。

## Windows 浏览器书签接入

Windows 解锁保险库后可配对 Edge、Chrome 或 Firefox，插件也可直接连接 WebDAV。向导会逐步引导安装随附扩展，并在浏览器完成书签同步后显示结果。已启用扩展的配置可直接重连。Firefox 重启后需重新临时加载扩展。[三个浏览器的安装步骤](apps/Windows/README.md#连接-edgechrome-或-firefox-收藏夹)

## Mac 书签接入

仅书签扩展 2.1.5 自动协调写回，并携带上次确认的字段，避免排序变更覆盖另一端的新标题或 App 内备注；旧扩展的变更请求会提示升级。对于经实测的浏览器版本、单一且可核对的配置、已有纯网址目录，原生通道可在现有网址前插入或修改标题。删除直接由浏览器书签接口执行，整目录先删子项再删父项；移动、末尾追加、空目录、文件夹操作、混排和无法确认的配置也自动使用扩展。原生写入回执不确定时先核对实际书签；原生新增结果未能唯一识别时暂缓这一轮，避免重复创建。[Edge 和 Aegis 的逐项测试及 iPhone 方案](docs/02-compatibility-and-feasibility.md#edge-和-aegis-自动选路)

在「同步与连接」中仅选择收藏夹，启用「Mac 解锁期间允许此收藏夹后台同步」后生成配对密钥。每个配置首次确认合并后，扩展自动传播本地变动并定期拉取。Mac 会话锁定、睡眠、手动锁库或退出 Gsync 后暂停。

本次已恢复日常资料及 Chrome、Firefox 的原配对，实测自动新增、标题修改和删除；结束时原有 332 条书签、目录及顺序与备份一致。Firefox 当前使用临时加载，退出浏览器后需要重新加载。独立 `--profile` 启动会明确标注资料隔离；“仅保存在本机”表示尚未设置设备间同步位置，与本机浏览器同步分别显示。过程与能力缺口见 [日常来源恢复记录](reports/2026-11-19-real-source-sync.md)。

在「同步与连接」为已解锁的收藏夹开启「Safari 文件后台交换」，可从固定输入目录合并书签并写出 Safari ZIP。普通配置使用 `~/PBsync-书签交换/<收藏夹标识>/`，独立 `--profile` 使用该资料下的 `书签交换/`。来源依次查找 `待导入/Safari-收藏夹.zip`、`Safari-收藏夹.html`、`Bookmarks.html`，输出放入 `已导出/`。后台失败显示状态，手动检查文件可选择并记住替代路径。旧文件不会重复导入，文件缺项不触发删除，内容相同的输出不会重复写入。覆盖旧输出前保留历史副本。App 运行且收藏夹解锁时处理，锁屏、手动锁定或退出时暂停。**Safari 导入仍由 Safari 端完成。**

## 扩展

完整扩展为 2.2.0，可通过桌面配对或直连 WebDAV 访问保险库。仅书签扩展为 2.1.7。两种 Firefox 包均要求 Firefox 142 或更高版本。构建会记录 ZIP 的版本、权限和 SHA-256，常驻安装需要 AMO 签名。具体步骤见 [Firefox 签名准备](distribution/FIREFOX.md)。

`build/extensions/chromium` 用于 Chrome／Edge／Aegis 的开发者加载；Firefox 包位于 `build/extensions/firefox`。仅书签版位于 `build/extensions/chromium-bookmarks` 与 `build/extensions/firefox-bookmarks`。每种浏览器都需要单独验收。

```sh
python3 scripts/install-native-host.py --browser chrome --extension-id 扩展ID --profile "$PWD/build/acceptance"
```

为 Chromium 系浏览器添加 `--bookmark-profile` 并指定实际日常配置目录，可启用原生书签写入候选。宿主只读取该目录的书签和配置标识来核对目标，数据变更由浏览器自身执行。省略此参数时使用扩展写入。该命令只在你明确指定浏览器后安装本机通信清单。已有不同清单会拒绝覆盖。Aegis 需明确 `--manifest-dir`，脚本不猜测或修改另一个项目。配对密钥在 App 的“同步与连接”中生成，粘贴到扩展设置。消息在扩展与 App 之间进行认证加密；默认填充需要 App 确认。

## 外部来源

`tools/connectors/connector.py` 处理合成或用户主动提供的 1PUX／KDBX，以及明确授权的 1Password CLI 保险库。秘密使用受控环境或交互输入，不放到命令参数中。连接器输出可能包含明文，请通过受控管道交给 `pbsync import --format connector`，或使用权限为 0600 的临时文件并按明确生命周期处理。

KDBX 仅生成候选、独立重新加载并核对未知字段与附件，始终不替换原文件；`--apply` 会明确拒绝。候选附带来源 SHA-256 和生成期间来源是否变化的状态，需在来源客户端核对与合并；这不是持续双向写回完成。1Password CLI 在缺少经验证的原子版本条件时拒绝自动覆盖，不把“预览候选”描述成双向同步完成。

本机临时签名构建升级后，旧来源的登录钥匙串访问可能需要重新授权。连接页仍可浏览，授权入口位于「连接来源」中的「恢复来源钥匙串授权」。

合成 KDBX 已通过 App 自动新增、更新、来源失联恢复、候选回读，以及锁定和同一构建重启后的读取恢复检查。暂时缺少来源文件不再永久关闭连接；文件恢复后自动重试，授权失败仍暂停等待处理。KDBX 回收站及其子目录不作为活动条目导入；来源缺少条目仍只报告缺失，不自动删除 App 中的数据。结果和升级授权边界见 [来源续验记录](reports/2026-11-20-source-read-and-firefox.md)。

## 本地云与 WebDAV

Windows 上双击 `build/windows/PBsync-WebDAV.exe`，在窗体中选择数据目录、填写账号和密码，点击「启动服务」即可取得客户端连接地址。[Windows WebDAV 窗体与构建说明](apps/Windows/README.md#windows-webdav-服务窗体)

`services/local/server.py` 只监听 `127.0.0.1`，不打开公网端口。凭据从项目之外或 `build` 中的专用测试秘密文件读取，数据根目录只保存密文对象。文件夹本身不提供跨设备传输；需要用户选择可在设备间传输的目录提供器。

## 许可证与发布

Ver 5.5 提供 Apple Silicon Mac 安装镜像、iOS 模拟器 App、Android 签名 APK 和 Windows x64 可执行文件。各包适用环境和 SHA-256 校验清单见 [GitHub 预发布下载页](https://github.com/gcsagroup/gsync/releases/tag/v5.5)。

项目自有代码采用 [MIT 许可证](LICENSE)，源码托管于 [gcsagroup/gsync](https://github.com/gcsagroup/gsync)。第三方依赖遵循各自的许可证。桌面可选 `pykeepass` 使用 GPL-3.0，相关依赖及分发影响见 [依赖说明](docs/11-engineering-and-dependencies.md)。各端安装包与商店分发的状态以相应构建和验收记录为准。
