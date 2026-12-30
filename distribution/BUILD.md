# PB Sync 内部候选的构建与恢复

源码包白名单包含 Apple 工程引用的品牌图、移动字体、登录页图集，以及跨平台回归使用的 Windows 浏览器测试脚本和 Qt 收藏筛选脚本。缺少必需输入、输入路径重定向、归档重名或回读不一致都会阻止替换原候选。

项目自有代码采用 MIT 许可证，完整授权文本位于仓库及源码归档根目录的 `LICENSE`。归档内的 `distribution/dependencies.json` 将每个锁定依赖映射到它自己的授权文本。Mac 和 iPhone 的主程序及凭据扩展中均附 ZIPFoundation 的 MIT 文本。Mac 包内的 pbsync-connector 包含解释器及文件连接器依赖，授权文本在 Contents/Resources/ConnectorNotices。安装后的 1PUX、KDBX 不需要 Python、Homebrew 或源码。可选的 1Password 在线连接仍需用户自行安装并授权官方 op CLI。

在项目根目录执行下列命令。本轮环境为 Xcode 27.2、XcodeGen 2.46.0、Python 3.14、Node.js 及 iOS 26.5 模拟器。构建需要访问 Package.resolved 所列的 Swift 依赖或其已有缓存，以及锁文件对应的 Python 包。

```sh
python3 -m venv .venv
.venv/bin/python -m pip install -r tools/connectors/requirements-lock.txt
python3 -m venv build/f14-pack-env
build/f14-pack-env/bin/python -m pip install -r tools/connectors/requirements-build.txt
python3 scripts/build.py mac
python3 scripts/package-mac.py
python3 scripts/build.py ios
python3 scripts/build.py cli
python3 scripts/validate.py
```

Mac 固定路径是 `build/PB Sync.app`。以 `open -n "build/PB Sync.app" --args --profile "$PWD/build/clean-acceptance"` 启动空配置，需选用尚未使用的目录。在新 iPhone 模拟器安装 `build/apple/Build/Products/Debug-iphonesimulator/PB Sync.app`。将 `fixtures/format-v1/synthetic-v1.gsync` 放在该模拟器可浏览的文件夹，通过「从备份连接」选取文件。合成样本的口令与恢复密钥位于同目录的 `expected.json`。预期读到 12 项。真实备份应单独保管解密材料。

`python3 scripts/validate.py --release-check --ui-receipt <实操回执.json>` 运行相同套件并检查发布条件。本地测试错误返回 1，发布条件未齐返回 2。未提供界面回执会标为待实操。回执记录实操现象及本次包内主程序和扩展的 CDHash。新包须重做界面检查。详见 `scripts/candidate_checks.py` 中的必测操作及 `distribution/open-gates.json` 中的逐项待办。

桌面源码通过独立进程调用 `pykeepass`。锁定环境使用 GPL-3.0 的 pykeepass 4.2.0，另有 XML、密钥派生等传递依赖。公开分发前需复核最终打包组合，提供对应许可、声明及适用的源代码材料。内部镜像位于 build/distribution/PB Sync-Mac-版本-构建号.dmg。挂载后将 App 复制到应用目录，弹出镜像后启动。当前只验证 Apple Silicon、macOS 27.0.1 的临时签名包；内置 Python 最低系统标记为 26.0。完成签名及实际安装验收后，分别保留 Mac 分发、TestFlight、App Store 的回执。GitHub 与公开云由负责人另行发布。

生成本地源码候选使用 `build/f14-pack-env/bin/python scripts/prepare-source-kit.py`，固定输出到 `build/distribution/PBsync-source-candidate.zip`。归档包含构建输入、测试、合成样本、依赖许可与逐文件 SHA-256 清单，解压后可按上面的步骤构建。

后续平台可复用同一格式样本。安装 Java 17 或更高版本和 .NET 10 SDK 后，运行 `python3 scripts/platform-vectors.py`。JVM 验算由脚本提取的加密字段，.NET 直接读取备份 JSON。两者用主密码与恢复密钥分别解开同一数据密钥，核对解密正文的 SHA-256，并测试认证标签被改动后的拒绝行为。

实际送审阶段，将导出的两个商店 .app 放入本项目 build 目录，追加参数 `--store-apps MAC_APP IPHONE_APP --team TEAM_ID`。命令核对 Apple 信任链、团队、平台、主包和扩展权限及描述文件。收到真实签名产物后还需用它们的 CDHash 重新记录实操，并逐项完成 open-gates.json 的验收。当前候选按本机签名和模拟器路径验收。

## Ver 5.5 GitHub 预发布包

| 下载文件 | 安装方式 |
| --- | --- |
| `PBsync-5.5-macOS-Apple-Silicon.dmg` | 在 Apple Silicon Mac 挂载镜像，把 App 拖入应用程序目录。此包采用本机临时签名，尚未经 Apple 公证，macOS 可能阻止首次打开 |
| `PBsync-5.5-iOS-Simulator.zip` | 解压取得 `PBsync.app`，拖入已启动的 Xcode 模拟器窗口。此包仅适用于模拟器 |
| `PBsync-5.5-Android.apk` | 在 Android 模拟器或设备上安装签名 APK。已装调试版时，Android 会拒绝不同签名的覆盖安装，换包前请先确认已有可恢复的加密备份 |
| `PBsync-5.5-Windows-x64.exe` | 在 Windows x64 直接运行。EXE 使用系统运行库，未附 Authenticode 签名 |

下载页附 `SHA256SUMS.txt` 和第三方源码、许可归档。Mac 在终端进入下载目录后，可以用 `shasum -a 256 文件名` 同清单对应行核对。[Ver 5.5 下载页](https://github.com/gcsagroup/gsync/releases/tag/v5.5)

重新构建 Apple 下载包时，分别运行 `python3 scripts/build.py mac --configuration Release` 和 `python3 scripts/build.py ios --configuration Release`。Mac 使用上文的镜像脚本。iOS 将 `build/apple/Build/Products/Release-iphonesimulator/PB Sync.app` 用 `ditto -c -k --keepParent` 打包，保留整个 App。Windows 使用 `python3 scripts/build-windows.py`。

Android 从仓库根目录递增构建号，再构建非调试 APK。使用相同签名密钥才能发布可覆盖安装的更新。以下命令由 Android SDK 的 `apksigner` 提示输入密钥口令。

```sh
python3 -B -c 'import sys; sys.path.insert(0, "scripts"); import build; build.bump("android-release")'
gradle -p apps/Portable :android:assembleRelease :android:lintRelease
"$ANDROID_HOME/build-tools/35.0.0/apksigner" sign \
  --ks "$PBSYNC_ANDROID_KEYSTORE" --ks-key-alias "$PBSYNC_ANDROID_ALIAS" \
  --out build/PBsync-5.5-Android.apk \
  build/portable/android/outputs/apk/release/android-release-unsigned.apk
"$ANDROID_HOME/build-tools/35.0.0/apksigner" verify --verbose --print-certs build/PBsync-5.5-Android.apk
```
