# Gsync Android

Android 客户端在一个保险库内管理收藏夹和密码。没有最近记录时，欢迎首页提供「打开保险库」「新建保险库」「连接服务器」三个入口，服务器使用 WebDAV。手机竖屏纵向排列，宽屏可并排显示。

有最近记录时直接进入解锁页，点库名可切换保险库。验证期间在原按钮显示「正在解锁…」，失败后可原地重试。锁屏只显示库名和来源，详细位置可在解锁后的「同步」页查看。确认最近的本地文件不存在时，自动清除该记录并直接显示欢迎首页，不弹窗或显示错误。如果失效的是临时选择，仍保留上次成功打开的库。权限不足、无法确认文件状态或解锁凭据错误时保留原记录。

欢迎首页和解锁页均可使用「密码生成器」。默认生成 24 位密码，长度可调为 8 至 64 位，小写字母、大写字母、数字和符号至少选一类。点「复制密码」才写入系统剪贴板，关闭或切到后台时清空预览。独立生成器不会把密码写入保险库。

- 底部导航包含收藏夹、密码库、同步和 AI 助手。同次解锁中切换页面会保留收藏目录和各自的搜索条件。收藏夹可按标题或网址搜索，密码库也可按用户名搜索。
- 点右下角「＋」新增收藏或账号。点文件夹进入下一级，点条目查看或编辑。长按条目或点右侧「更多操作」打开底部菜单。右上角「空间操作」可进入回收站恢复条目。
- 网址旁的「更多操作」可在浏览器打开、复制网址或直接对该条目使用网页工具。账号编辑器与首页共用密码生成器。点「填入密码」仅更新草稿，不写入剪贴板，仍需保存账号。
- 从收藏夹的「空间操作」打开「网页工具」，可批量检测网址或导出 HTML、PDF、Markdown。点开有缺失提示的网页可查看资源名称、网址和失败原因。点「保存文件…」选择位置，多文件会打包成 ZIP。[网页工具使用说明](../../README.md#收藏夹网页工具)
- 点击「新建保险库」直接选择本地目录，取消后不会创建文件。旧版保存在应用内的保险库仍可打开。建议选择本机「文档」下的文件夹。系统分区存储只授予目录访问权时，应用使用临时加密工作文件，保存时在所选目录校验新副本后替换原件。工作文件在最后一个连接关闭后清理。不要用其他应用同时修改同一文件。若保存被强行中断，请检查目录中的 `.previous.gsync` 副本。其他文件提供方须支持原地随机写入、文件锁和同目录事务日志。
- 在「同步」页点库名展开或收起详细位置，「完整备份」只写出加密副本，「恢复到新文件」会验证并打开新库。点「保存恢复密钥」需复验主密码。具备强生物识别的设备可按本地库位置分别启用解锁，切到后台会锁定当前库。
- 本地库点「开启同步」，输入 WebDAV 目录地址和服务器账号。只读检查后，空目录需要确认本地主密码，已有同源库需要远端主密码或恢复密钥。不同保险库不能合并。授权按文件和库身份用 Android Keystore 加密保存。
- 本地解锁后自动双向同步。编辑后约 0.8 秒发起交换，正常每 20 秒检查一次，失败约 30 秒重试，也可点「立即同步」。锁定后停止调度，离线期间可继续保存本地修改。「断开同步」仅移除本机授权，保留双方数据。
- 首页「连接服务器」直接读写远端密文对象，收到清单提交确认后才显示已保存。若选择记住 WebDAV 登录信息，Android Keystore 保护访问凭据，下次输入主密码或恢复密钥即可解锁。
- 浏览器和密码管理器的来源接入、Android 系统级后台任务需要单独验证。

## AI 助手

右上角齿轮可配置 OpenAI、Claude、Gemini、Grok 或 Ollama。API 地址可选或手填，点模型获取列表，支持筛选和手填原始 ID。输入栏可切换模型。设置由 Android Keystore 加密，按库身份和位置保存在本机。正式版本要求 HTTPS，调试版还可访问本机回环服务。

每次解锁保留一个对话，切页保留草稿，锁定后清除对话和阅读缓存。普通提问发送消息和近期上下文。整理、总结、对比、推荐阅读顺序等预设可直接发起提问。在对话中确认范围后才读取网页，模型接收所选标题和正文，分类时另附最多 32 个候选目录名。密码区、书签备注和附件不参与。

手机每批最多选择 12 篇，最多同时读取 4 篇公开 HTTPS 静态网页。分页、正文不完整或超过单篇上限的网页显示为待补读。展开阅读记录可查看各篇状态。同次解锁复用成功取得的正文，最近一批完整分析在模型、问题、范围和库版本不变时可复用。

分类建议只在「查看整理结果」中勾选并确认后写入。可移入已有目录，或在收藏夹栏下创建单层目录。库版本变化时需要重新整理。

## 构建

重构分支使用 Gradle Wrapper 9.9.3、Android Gradle Plugin 9.5.3、SDK Platform 37.2、Build Tools 37.0.0、NDK r30（30.0.16248370）、CMake 4.4.2 和 Ninja 1.13.2。本机验证使用 Android Studio JBR 25.0.4.1，需包含 `javac` 和 `jlink`。将 CMake 和 Ninja 加入 PATH，或在本地 `local.properties` 中设置 `cmake.dir`。在 Android Studio 中打开 `apps/Portable`，选择 `android` 运行配置。

```sh
python3 -B scripts/build-android.py
```

构建日志位于 `build/portable/android-build-<构建号>.log`。调试安装包位于 `build/portable/android/outputs/apk/debug/android-debug.apk`。调试版可通过回环地址连接隔离 WebDAV，正式配置要求 HTTPS。

请使用专用 Android 10 及以上模拟器，关闭与宿主机的剪贴板同步，或通过 `emulator -avd <名称> -read-only -no-window -no-snapshot` 启动隔离副本。首屏和恢复密钥测试会写入并清空模拟器剪贴板，分别检查应用生成的敏感标记和系统回读的内容、标签与标记。同步工具重新写入纯文本时可能丢失这些元数据。安装调试包与 AndroidTest 包后，可运行以下验收。测试使用临时库、回环模型和合成网页，完成后还原最近位置。

```sh
adb shell am instrument -w -e landing yes org.gcsa.pbsync.test/org.gcsa.pbsync.android.VaultInteropTest
adb shell am instrument -w -e recovery yes org.gcsa.pbsync.test/org.gcsa.pbsync.android.VaultInteropTest
adb shell am instrument -w -e assistant yes org.gcsa.pbsync.test/org.gcsa.pbsync.android.VaultInteropTest
```

在专用模拟器通过系统选择器授予 `Documents/GsyncTest` 目录读写权限后，可使用 `-e documents yes` 验证新建、同名保护、修改后重开及备份。Windows 端的 `apps/Windows/tests/android_vault_check.py` 会在独立回环目录检查双向同步、冲突历史、附件、解锁重连和断开。

在已启用软键盘的 Android 11 及以上模拟器上，可追加 `-e ime yes` 检查搜索和对话时的可用空间。追加 `-e render yes` 会把合成测试页面绘制到应用私有目录，供核对排版。

启动器和解锁页共用 `drawable-nodpi/gsync.png`，直接取自 Windows 的 `Gsync.ico` 内嵌的 256 × 256 PNG。启动器外轮廓由 Android 系统决定。底部导航使用与 Windows 对应的矢量图标。其他界面图标使用 Google Material Icons 4.0.0，Apache 2.0 许可随 Android 安装包保留。[上游图标](https://github.com/google/material-design-icons/tree/4.0.0)

Windows 构建说明见 [Gsync Windows](../Windows/README.md)。
