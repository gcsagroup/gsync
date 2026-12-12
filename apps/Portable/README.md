# Gsync Android

Android 客户端在一个保险库内管理收藏夹和密码。首屏可以打开本地文件、新建保险库或连接远端 WebDAV 目录。再次打开时显示上次成功使用的位置。

- 底部导航包含收藏夹、密码库和连接。收藏夹可按标题或网址搜索，密码库也可按用户名搜索。条目菜单提供移动、回收站和恢复操作。
- 从收藏夹的「空间操作」打开「网页工具」，可批量检测网址或导出 HTML、PDF、Markdown。点开有缺失提示的网页可查看资源名称、网址和失败原因。点「保存文件…」选择位置，多文件会打包成 ZIP。[网页工具使用说明](../../README.md#收藏夹网页工具)
- 在「空间操作 → AI 服务设置」选择 OpenAI、Claude、Gemini 或 Grok，加载服务端提供的模型或手动填写模型名。OpenAI 兼容的本机服务也可使用这一入口。服务配置和 API 密钥由 Android Keystore 在本机保护。
- 在「空间操作 → AI 分类与总结」分析选中的收藏或当前目录。读完正文后，AI 用自己的话归纳并附原文依据。比较多篇时可查看共同点和结论差异。读取不完整的文章标为「待补读」，保留在原目录；分类移动需要确认。
- 如需使用原有的独立收藏夹或密码库，点启动页的「打开旧版独立空间」。它沿用原数据文件、旧版 WebDAV 同步、备份恢复和收藏 AI。按系统返回键可回到统一保险库入口。
- 新建时可选择应用保险库目录或系统授权的本地目录。通过系统文件选择器读写时，文件提供方须支持原地随机写入、文件锁和同目录事务日志。
- 收藏夹和密码库支持新建、编辑及恢复，密码库可以单项显示密码。
- WebDAV 直接读写远端密文对象，收到清单提交确认后才显示已保存。若选择记住 WebDAV 登录信息，Android Keystore 保护访问凭据，下次输入主密码或恢复密钥即可解锁。
- 浏览器和密码管理器的来源接入、Android 系统级后台任务需要单独验证。

## 构建

工程使用 Gradle Wrapper 9.9.3、Android Gradle Plugin 9.5.3、SDK Platform 37.2、Build Tools 37.0.0、NDK r30（30.0.16248370）、CMake 4.4.2 和 Ninja 1.13.2。本机验证使用 Android Studio JBR 25.0.4.1，需包含 `javac` 和 `jlink`。将 CMake 和 Ninja 加入 PATH，或在本地 `local.properties` 中设置 `cmake.dir`。在 Android Studio 中打开 `apps/Portable`，选择 `android` 运行配置。

```sh
python3 -B scripts/build-android.py
```

构建日志位于 `build/portable/android-build-<构建号>.log`。调试安装包位于 `build/portable/android/outputs/apk/debug/android-debug.apk`。调试版可通过回环地址连接隔离 WebDAV，正式配置要求 HTTPS。

界面图标使用 Google Material Icons 4.0.0，Apache 2.0 许可随 Android 安装包保留。[上游图标](https://github.com/google/material-design-icons/tree/4.0.0)

Windows 构建说明见 [Gsync Windows](../Windows/README.md)。
