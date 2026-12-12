# 收藏夹 AI 整理验收

下文的 `build/` 路径为本机验收记录，路径从项目根目录起算。测试用例和合成样本可在仓库中查看。

Ver 6.0 实际验证使用独立的合成收藏夹。测试自行生成解锁材料，模型只收到了合成网页、候选目录和合成归纳资料。

| 环境 | 实测结果 |
| --- | --- |
| macOS，构建 275 | 界面中配置无密钥的本机服务，分析 5 条收藏。2 条有摘要和建议，3 条待补读。查看带来源的归纳，确认后只移动了选中的 2 条。 |
| iOS 模拟器，构建 276 | 从收藏夹进入模型设置、分析、归纳、跳过与全选，确认后核对目录，可从来源打开 Safari。还在 375 点宽的 iPhone SE 模拟器核对过操作按钮。 |
| Android 15 模拟器，构建 275 | 查看逐篇建议、归纳及来源，确认目录移动后，从加密库回读。归纳覆盖 1/2 时只引用已读文章。读取中锁屏能取消任务，测试库前后逐字节相同。 |
| Windows 11，构建 273 | 5 条同标题收藏产生 2 条有效结论和 3 条待补读。实测新建目录、从归纳定位来源、重开库和任务中锁定。 |
| Chrome 独立配置 | 通过真实扩展与原生通信宿主同步。确认前原目录有两条，确认后目标目录有两条，浏览器书签 ID 保持。浏览器改名、调序后，重新解锁 PBsync，两条摘要及手写备注逐字保留。 |

长文样本标题为「旅行手记」，决定分类的事实位于第二页末段。本机 9B 模型通过实际客户端分析流程读完三个分段，选择已有的「海洋科学」目录，摘要写出了潮汐驱动盐度变化。各端界面验收另用可重复的回环模型替身，覆盖成功、缺页、登录和只有标题的页面。分段截断测试检查最终分类与总结调用次数为零。

首版读取 HTML 和纯文本。同站、可识别的文章分页会继续读取。遇到登录墙、显式加载占位、无法读取的后续页、仅有导语、超限等情况，会显示待补读原因。站点静默提供节选，又没有给出任何节选标识时，单靠公开网页无法证明发布方已给出原稿全文。移动端验收使用模拟器，本次未做商店发布。

统一回归 117 项全部通过，另通过独立加密和文件格式检查，以及 Android 存储的 3 项专项测试。第二个同步副本回读到了相同的摘要、手写备注、目录与待补读记录。

本机记录包括 真实模型输出（`build/ai-bookmarks-qa/real.log`）、Mac 界面测试（`build/ai-bookmarks-qa/mac-test/run4.xcresult`）、iOS 界面测试（`build/ai-bookmarks-qa/ios/config-final.xcresult`）、Android 归纳截图（`build/ai-bookmarks-qa/android/overview.png`）、Windows 验收结果（`build/windows/qa-ai/result.json`）和 Chrome 往返结果（`build/ai-bookmarks-qa/browser/receipt.json`）。[全文回归用例](../Tests/PBsyncCoreTests/BookmarkAITests.swift)及[本机样本站](../Tests/bookmark_ai_fixture.py)随源码保存。

## Ver 6.1 模型设置

Mac 构建 286 已安装到本机。从主设置打开「AI 模型与 API」，点击「加载模型」后，选择框显示了原先使用的 Huihui 9B 模型。真实服务返回 7 个模型，点击「测试连接」收到有效回复。用合成的两页文章试运行，三个正文分段全部读完，模型将文章归入「海洋科学」，摘要包含了末页的潮汐结论。此次验证未读取用户收藏。

iOS 构建 287 在 375 点宽的 iPhone SE 模拟器上通过了加载列表、选择模型、保存后重启和取消更改测试。统一自动化回归 122 项通过。该版本用于本机试用，未对外发布。

## Ver 6.2 的四种 API 兼容格式

在 API 地址上方选择 OpenAI、Claude、Gemini 或 Grok。本机 OpenAI 兼容服务沿用原收藏夹的地址与模型。测试使用了四家公布的接口格式，分别参照 [OpenAI Chat Completions](https://platform.openai.com/docs/api-reference/chat)、[Claude Messages](https://platform.claude.com/docs/en/api/messages/create)、[Gemini generateContent](https://ai.google.dev/api/generate-content) 和 [Grok Chat Completions](https://docs.grok.com/developers/model-capabilities/legacy/chat-completions)。云端协议通过本机模拟服务验证，未使用商业账户或真实云端密钥。

Mac 构建 299 安装到本机后，在日常收藏夹选中 OpenAI 并填写 `http://127.0.0.1:8000/v1`，加载模型和测试连接均成功。点「保存」回到「AI 整理」后，从窗口和持久设置均读回 `Qwen3.8-Flash-Next-Uncensored-oQ4e-100K-MTP`。本机整理窗口显示将要使用的模型。iOS 构建 301 在 375 点宽的模拟器上验证了全部四个按钮和切换回读。 Windows 构建 300 在 Windows 11 上实操了格式选择、模型加载与保存，统一回归 130 项通过。

同一个真实 Qwen 读完两篇合成文章，正确识别第一篇末页的潮汐结论与第二篇的暴雨排水差异。模型的综合归纳额外推测了原文未注明的地理背景，分类与总结仍需核对来源。本次模型测试没有读取用户收藏。

Mac 安装版设置截图（`build/ai-bookmarks-qa/providers/Mac-四种API兼容格式.png`） · Mac 设置实测（`build/ai-bookmarks-qa/providers/installed-mac.json`） · 真实模型全文测试（`build/ai-bookmarks-qa/settings/live-settings-l3rclt2b/real38-schema-297.log`） · iPhone SE 设置截图（`build/ai-bookmarks-qa/ios-model-list/provider-301-screens/four-formats.png`） · Windows 协议验收（`build/windows/qa-ai/provider-schema-result.json`）

## 只用读完的正文生成摘要与分类

Mac Ver 6.2（316）已修复先前归纳擅自加入「河口或近岸水域」的问题。读取完收藏里的所有网址与可识别分页后，模型逐段选出正文，再从中选择摘要、要点和分类依据。应用按所选编号从本次读取的正文取回原文。新目录名也须逐字出现在显示的分类依据里。跨篇归纳将引文与各自的收藏来源放在一起，展示的共同主题词必须出现在每一条所引原文中。

复测使用原来的五条合成收藏以及本机 Qwen3.8-Flash-Next，网页和原文没有改动。两条旧摘要先显示「待补读」，重新读取后的 Mac 界面结果如下。

| 收藏 | 实际结果 |
| --- | --- |
| 旅行手记 | 读完第二页，归为「海洋科学」。摘要直接显示「潮汐末段：复核后的真正结论是潮汐驱动盐度变化，研究主题属于海洋科学。」 |
| 站点对照 | 归为「海洋科学」。摘要直接显示「对照站点的观测显示，暴雨排水影响盐度超过潮汐。结论取决于站点与观测期。」 |
| 缺页、登录限制、只有标题 | 三条均显示「待补读」和原因，没有摘要、分类建议或归纳引用。 |

两篇归纳显示原文共有的词「盐度」。三个摘录逐条对回各自来源，没有新增地理背景，原文重复的要点只显示一次。另有回归用例故意返回伪造地名、目录、段落编号和来源，验证这些内容无法作为有效结果显示。统一自动回归通过 135 项。隔离界面验收另覆盖 iPhone SE（318）（`build/ai-bookmarks-qa/evidence/ios-318/screens/report.png`）、Android（315）（`build/ai-bookmarks-qa/evidence/android/receipt.json`） 和 Windows 11（317）（`build/windows/qa-ai/dedup-result.json`）。这些平台采用可重复的本机模型替身。网页若无任何提示地仅返回节选，客户端仍无法与发布者未提供的全文比较。

实际归纳截图（`build/ai-bookmarks-qa/evidence/mac-316/03-report.png`） · 逐条引文与来源核验（`build/ai-bookmarks-qa/evidence/mac-316/verified.json`） · 真实模型与缺页结果（`build/ai-bookmarks-qa/settings/live-settings-l3rclt2b/verified38-308.log`）

## 12 月 9 日用两篇原文复测

在本机安装的 Mac 版 6.2（372）打开独立测试收藏夹，使用已保存的 Qwen3.8-Flash-Next 重新读取上述五条收藏。模型读完正文后改写摘要，每个结论附有原文段落和来源。「核对原文」可在结论下展开。两篇完整文章的分类建议均为「海洋科学」。

| 项目 | 实际归纳 | 可核对的依据 |
| --- | --- | --- |
| 共同点 | 两篇都在探讨哪些因素会使盐度发生变化。 | 《旅行手记》末页把盐度变化与潮汐联系起来。《站点对照》比较了暴雨排水与潮汐对盐度的影响。 |
| 《旅行手记》的结论 | 文章用潮汐解释观测到的盐度变化。 | 第二页写有「潮汐驱动盐度变化」。 |
| 《站点对照》的结论 | 在该站点和观测时段内，暴雨排水对盐度的影响超过潮汐。 | 原文写有「暴雨排水影响盐度超过潮汐。结论取决于站点与观测期。」 |

缺少末页、要求登录、仅有标题的三条均标为「待补读」。逐条检查确认这三条没有摘要或分类建议，跨篇归纳只引用两篇已读完的文章。实测过程中，本机模型曾因可用内存不足中断，重新读取后完成。拼接不同原句的可选要点也已从结果中剔除。安装版归纳窗口（`build/ai-bookmarks-qa/evidence/mac-synthesis/03-report.png`） · 展开两篇原文（`build/ai-bookmarks-qa/evidence/mac-synthesis/04-quotes.png`） · 逐条核验结果（`build/ai-bookmarks-qa/evidence/mac-synthesis/verified.json`）

统一自动测试通过 139 项。iPhone SE 模拟器与 Android 模拟器分别使用本地模拟服务验证了归纳窗口。Windows 6.2（371）已构建，23 组 Windows 逻辑用例在 Mac 上运行通过。本轮 Windows 远程连接中断，原生窗口尚未复测。统一测试（`build/validation-20261209-232215-821676/summary.json`） · iPhone SE 界面测试（`build/ai-bookmarks-qa/evidence/ios-synthesis/app-test.log`） · Android 界面测试（`build/ai-bookmarks-qa/evidence/android-abstractive/verified.json`） · Windows 逻辑用例（`build/windows/paraphrase-mac-clauses-final.log`）
