// 用回环模型替身与临时 SQLCipher 库验证 Windows Qt 复用的 AI 协议和归档契约。
#include "bookmark_web.hpp"
#include "sql_vault.hpp"
#include "bookmark_roots.hpp"
#include "bookmark_reader.h"
#include <clocale>
#include <iostream>
#include <windows.h>
#include <wincrypt.h>

using namespace pb;

static void verify(bool ok, const char* message) {
    if (!ok) throw Fault(message);
}

// 回环站点要收到四个同时在途的请求才会放行。单篇失败不能影响进度、结果顺序和取消语义。
static void checkParallelReading(const std::string& base, const Entry& example, const AISettings& config) {
    std::vector<Entry> inputs(8, example);
    for (size_t i = 0; i < inputs.size(); ++i) {
        inputs[i].id = std::to_string(i);
        inputs[i].urls = {base + "/parallel?index=" + inputs[i].id};
    }
    std::atomic_bool cancel{};
    size_t progress = 0;
    auto result = analyzeBookmarks(inputs, Json::array(), config, cancel, [&] { ++progress; });
    verify(progress == inputs.size() && result.reviews.size() == inputs.size(), "并发阅读进度遗漏");
    for (size_t i = 0; i < inputs.size(); ++i)
        verify(result.reviews[i].item.id == inputs[i].id && result.reviews[i].analysis.at("status") == "pending",
               "并发阅读结果错位");
    auto probe = example;
    probe.urls = {base + "/parallel-check"};
    auto check = analyzeBookmarks({probe}, Json::array(), config, cancel, [] {});
    verify(check.reviews.front().analysis.at("status") == "complete", "同时读取数未达到四条或超过上限");
    progress = 0;
    try {
        analyzeBookmarks(inputs, Json::array(), config, cancel, [&] { ++progress; cancel = true; });
    } catch (const Fault&) {
        verify(progress == 1, "取消后还在报告新进度");
        return;
    }
    throw Fault("取消后仍返回了部分阅读结果");
}

// 重新解锁后用拒绝生成的模型验收，确保两篇摘要和跨篇结论都能从加密结果恢复。
static void checkReadingCache(Vault& vault, const std::vector<Entry>& inputs, const Json& folders,
                              AISettings config, const AIBatch& original, const Path& file) {
    std::vector<Entry> snapshot;
    vault.bookmarkURLs(&snapshot);
    const auto find = [&](size_t i) {
        for (const auto& row : snapshot)
            if (row.id == inputs[i].id) return row;
        throw Fault("阅读快照漏掉了收藏");
    };
    auto first = find(0), second = find(1);
    verify(first.notes.empty() && first.password.empty() && reusableBookmarkAnalysis(first) &&
           !reusableBookmarkAnalysis(find(2)), "阅读快照泄露私密字段或复用了待补读结果");
    const AIReadOptions cache{false, [&](const Bytes& key) { return vault.loadAIDigest(key); }};
    std::atomic_bool cancel{};
    auto blocked = config;
    blocked.model = "qa-redirect";
    auto batch = analyzeBookmarks({first, second}, folders, blocked, cancel, [] {}, cache);
    verify(batch.reviews[0].cached && batch.reviews[1].cached && batch.newDigestKey.empty() &&
           batch.digest == original.digest && batch.reviews[0].folderID == original.reviews[0].folderID &&
           batch.reviews[0].reason == original.reviews[0].reason, "重开或移动后未复用摘要、分类或跨篇结论");
    std::vector<AIChange> unchanged{{first.id, first.revision, batch.reviews[0].analysis}};
    vault.applyAI(unchanged);
    verify(unchanged[0].revision == first.revision, "缓存命中生成了多余修订");
    auto reversed = analyzeBookmarks({second, first}, folders, blocked, cancel, [] {}, cache);
    verify(!reversed.digest.is_object() && !reversed.digestError.empty(), "跨篇引用误用了其他来源顺序");
    auto legacy = first;
    legacy.analysis.erase("classification");
    auto reused = analyzeBookmarks({legacy, second}, Json::array(), blocked, cancel, [] {});
    verify(reused.reviews[0].cached && reused.reviews[1].cached && reused.reviews[0].folderID.empty() &&
           reused.reviews[1].folderID.empty(), "旧摘要或已删除目录导致重复阅读全文或错误分类");
    legacy.analysis.erase("summaryQuotes");
    verify(!reusableBookmarkAnalysis(legacy), "缺少原文依据仍命中缓存");
    second.urls.push_back(inputs[2].url);
    auto mixed = analyzeBookmarks({first, second}, folders, config, cancel, [] {}, cache);
    verify(mixed.reviews[0].cached && !mixed.reviews[1].cached &&
           mixed.reviews[1].analysis.at("status") == "pending", "网址变化未重读或影响了其他条目");
    auto refresh = analyzeBookmarks({first}, folders, blocked, cancel, [] {}, AIReadOptions{true});
    verify(!refresh.reviews[0].cached && refresh.reviews[0].analysis.at("status") == "pending" &&
           !refresh.reviews[0].error.empty(), "主动重读仍返回缓存");

    // 密文被修改后只丢弃辅助缓存，不能影响已入库的文章和原文依据。
    auto sealed = readFile(file);
    verify(std::string(sealed.begin(), sealed.end()).find("暴雨排水") == std::string::npos, "跨篇依据以明文落盘");
    sealed.back() ^= 1;
    writeAtomic(file, sealed);
    verify(vault.loadAIDigest(original.newDigestKey).is_null() && reusableBookmarkAnalysis(vault.detail(first.id)),
           "损坏的跨篇缓存影响了单篇阅读");
}

// 输入仅为回环测试站地址和新的临时目录，不打开用户保险库。
int wmain(int argc, wchar_t** argv) {
    if (argc != 3) return 2;
    try {
        const auto base = utf8(argv[1]);
        for (const std::string html : {
                 "<article><p>这是看似完整的文章。</p></article><p>这是正文容器外面遗漏的独立段落。</p>",
                 "<article><p>这是看似完整的文章。</p></article><div>正文加载中</div>"}) {
            std::unique_ptr<char, decltype(&pb_free_page)> page(
                pb_ai_page((base + "/sample").c_str(), html.data(), html.size(), 1), pb_free_page);
            verify(page != nullptr, "共享阅读器未返回结果");
            auto parsed = Json::parse(page.get());
            verify(parsed.at("text") == "" && !parsed.at("reason").get<std::string>().empty(),
                   "读取到部分页面时仍将内容送入分析");
        }
        // “研”的 UTF-8 中间字节是 A0。切换字符区域后也须逐字保留同一段正文。
        const std::string previousLocale = std::setlocale(LC_CTYPE, nullptr);
        const std::string original = "研究记录了盐度的变化，保留原文中的研究用词。";
        const auto html = "<article><p>" + original + "</p></article>";
        for (const char* locale : {"C", ".UTF-8", "en_US.UTF-8"}) {
            if (!std::setlocale(LC_CTYPE, locale)) continue;
            std::unique_ptr<char, decltype(&pb_free_page)> parsed(
                pb_ai_page((base + "/utf8").c_str(), html.data(), html.size(), 1), pb_free_page);
            verify(parsed && Json::parse(parsed.get()).at("text") == original, "研究的 UTF-8 字节未逐字保留");
        }
        std::setlocale(LC_CTYPE, previousLocale.c_str());
        const Path root = argv[2];
        std::filesystem::create_directories(root);
        const auto file = root / L"bookmarks.gsync";
        auto vault = Vault::view(SqlVault::create(file, "ai-fixture-only"), root, true);
        Entry folder;
        folder.kind = "folder";
        folder.title = "海洋科学";
        auto folderID = vault->save(folder);
        auto folderEntry = vault->detail(folderID);
        std::vector<Entry> inputs;
        for (const auto* path : {"/long", "/second", "/broken", "/gate", "/empty"}) {
            Entry item;
            item.kind = "bookmark";
            item.title = "旅行";
            item.url = base + path;
            item.notes = "保留手写备注";
            inputs.push_back(vault->detail(vault->save(item)));
        }
        auto multiple = inputs.front();
        multiple.id = "test-only";
        multiple.urls.push_back(base + "/broken");
        auto options = Json::array({{{"id", folderID}, {"name", "海洋科学"}}});
        std::atomic_bool cancel{};
        AISettings config{base + "/v1/chat/completions", "qa", "synthetic-key"};
        vault->saveAISettings(config);
        verify(vault->loadAISettings().key == config.key, "模型密钥未在本机回读");
        Path settingsFile;
        for (const auto& entry : std::filesystem::directory_iterator(root))
            if (entry.path().extension() == L".dpapi") settingsFile = entry.path();
        auto encrypted = readFile(settingsFile);
        verify(std::string(encrypted.begin(), encrypted.end()).find(config.key) == std::string::npos,
               "密钥以明文保存");
        DATA_BLOB sealed{static_cast<DWORD>(encrypted.size()), encrypted.data()}, clear{};
        bool readableWithoutVault =
            CryptUnprotectData(&sealed, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &clear);
        if (readableWithoutVault) {
            SecureZeroMemory(clear.pbData, clear.cbData);
            LocalFree(clear.pbData);
        }
        verify(!readableWithoutVault, "缺少收藏夹秘密时仍可解密配置");
        auto unsupported = config;
        unsupported.endpoint = "http://example.org/v1/chat/completions";
        bool blocked = false;
        try {
            validateAISettings(unsupported);
        } catch (const Fault&) {
            blocked = true;
        }
        verify(blocked, "模型端点接受公网明文连接");
        // 仅验证配置，不请求公网。官方可匿名浏览模型，推理需密钥；相似域名仍是独立自建服务。
        AISettings cloud{"https://ollama.com/api", "qa", "", "ollama"};
        validateAISettings(cloud, false);
        blocked = false;
        try {
            validateAISettings(cloud);
        } catch (const Fault& error) {
            blocked = std::string(error.what()).find("Ollama API") != std::string::npos;
        }
        verify(blocked, "官方 Ollama 推理错误地允许空密钥");
        cloud.key = "fixture-provider-token";
        validateAISettings(cloud);
        validateAISettings({"https://ollama.com.example.test/api", "qa", "", "ollama"});
        // Ollama 本地地址既可填根路径也可填完整端点，标签与命名空间不应被当成路径拆开。
        for (const std::string suffix : {"", "/api/", "/api/chat", "/api/tags"}) {
            const AISettings local{base + suffix, "", "", "ollama"};
            verify(listAIModels(local, cancel) == std::vector<std::string>({"gemma3:4b", "lab/notes:latest",
                                                                           "qwen3:14b", "qwen3:8b"}),
                   "Ollama 原生模型列表或名称解析错误");
        }
        const std::vector<std::string> providers{"openai", "claude", "gemini", "grok", "ollama"};
        for (const auto& provider : providers) {
            auto path = base + "/" + provider + (provider == "ollama" ? "/api/chat" : provider == "gemini" ? "/v1beta" : "/v1");
            auto gateway = path + "?via=qa%2Fgateway%2Bnode";
            AISettings service{gateway, "qa-z", "fixture-provider-token", provider};
            auto listed = listAIModels(service, cancel);
            verify(listed == std::vector<std::string>({"qa-a", "qa-z"}), "模型列表分页、过滤或去重失败");
            auto analysis = analyzeBookmarks({inputs[0], inputs[2]}, options, service, cancel, [] {});
            verify(analysis.reviews[0].analysis.at("summary").get<std::string>().find("潮汐") !=
                           std::string::npos &&
                       analysis.reviews[1].analysis.at("status") == "pending",
                   "服务商未依据全文完成分类和归纳");
            for (const std::string mode : {"qa-truncated", "qa-blocked", "qa-redirect"}) {
                auto bad = service;
                bad.model = mode;
                auto result = analyzeBookmarks({inputs.front()}, options, bad, cancel, [] {});
                verify(result.reviews.front().analysis.at("status") == "pending",
                       "接受了截断、拦截或跳转的模型回复");
            }
            auto bad = service;
            bad.key = "wrong";
            blocked = false;
            try {
                listAIModels(bad, cancel);
            } catch (const Fault&) {
                blocked = true;
            }
            verify(blocked, "错误密钥也能取得模型列表");
            bad = service;
            bad.endpoint += "&case=redirect";
            blocked = false;
            try {
                listAIModels(bad, cancel);
            } catch (const Fault&) {
                blocked = true;
            }
            verify(blocked, "模型列表接受了重定向");
            if (provider == "claude" || provider == "gemini") {
                bad = service;
                bad.endpoint += "&case=repeat";
                blocked = false;
                try {
                    listAIModels(bad, cancel);
                } catch (const Fault&) {
                    blocked = true;
                }
                verify(blocked, "模型列表接受了循环分页");
            }
            bad = service;
            bad.endpoint = "https://example.org/v1";
            blocked = false;
            try {
                validateAIKeyChange(service, bad);
            } catch (const Fault&) {
                blocked = true;
            }
            verify(blocked, "允许向新源发送原服务密钥");
            vault->saveAISettings(service);
            verify(vault->loadAISettings().provider == provider &&
                       vault->loadAISettings("openai").key == service.key,
                   "切换服务覆盖了其他服务的配置");
        }
        for (const auto& provider : providers)
            verify(vault->loadAISettings(provider).model == "qa-z", "切换后原服务配置丢失");
        for (const std::string mode : {"qa-format-required", "qa-format-object-only", "qa-format-400", "qa-format-422"}) {
            auto gateway = config;
            gateway.model = mode;
            gateway.endpoint = base + "/v1";
            auto review = analyzeBookmarks({inputs[0],inputs[1]}, options, gateway, cancel, [] {});
            verify(review.reviews.front().analysis.value("status", "") == "complete" && review.digest.is_object(),
                   "根地址展开或兼容 JSON 协商失败");
        }
        for (const std::string mode : {"qa-format-echo","qa-format-401","qa-format-403"}) {
            auto gateway=config;
            gateway.model=mode;
            auto review=analyzeBookmarks({inputs.front()},options,gateway,cancel,[]{});
            verify(review.reviews.front().analysis.value("status","")=="pending","无效回复或鉴权失败仍被分类");
        }
        checkParallelReading(base, inputs[0], config);
        const AIReadOptions cache{false, [&](const Bytes& key) { return vault->loadAIDigest(key); }};
        auto full = analyzeBookmarks(inputs, options, config, cancel, [] {}, cache);
        verify(full.reviews.size() == 5 && full.digest.is_object(), "归纳缺失");
        verify(full.reviews[0].analysis.at("summary").get<std::string>().find("潮汐") != std::string::npos &&
                   full.reviews[1].folderID == folderID,
               "长文末页未用于分类或摘要");
        for (size_t i = 2; i < 5; ++i)
            verify(full.reviews[i].analysis.at("status") == "pending", "不完整网页被分类");
        const std::string tail = "潮汐末段：复核后的真正结论是潮汐驱动盐度变化，研究主题属于海洋科学。";
        const std::string comparison = "对照站点的观测显示，暴雨排水影响盐度超过潮汐。结论取决于站点与观测期。";
        for (size_t i = 0; i < 2; ++i) {
            const auto& quote = i ? comparison : tail;
            const auto& record = full.reviews[i];
            verify(record.analysis.at("evidenceVersion") == 2 && record.analysis.at("summary") != quote &&
                       record.reason == quote && record.analysis.at("summaryQuotes") == Json::array({quote}) &&
                       record.analysis.at("points").size() == record.analysis.at("pointQuotes").size(),
                   "没有将归纳句和对应的原文分开保存");
        }
        auto verifyDigest = [&](const Json& digest) {
            for (auto key : {"themes", "differences"}) {
                verify(digest.at(key).size() == 1, "未分别展示共同点和结论差异");
                const auto& row = digest.at(key).at(0);
                const auto& text = row.at("text").get_ref<const std::string&>();
                verify(text != "盐度" && text != tail && text != comparison && row.at("quotes").size() == 2,
                       "未显示独立的归纳句和两条来源");
                std::map<std::string, std::string> byOwner;
                for (const auto& source : row.at("quotes")) {
                    byOwner[source.at("id").get<std::string>()] = source.at("text").get<std::string>();
                    verify(source.at("source") == (source.at("id") == inputs[0].id ? 1 : 2), "材料编号与来源不符");
                }
                verify(byOwner[inputs[0].id] == tail && byOwner[inputs[1].id] == comparison,
                       "归纳没有引用对应收藏的完整原文");
            }
            verify(digest.at("themes").at(0).at("text") != digest.at("differences").at(0).at("text"),
                   "共同点与不同结论被混为同一句");
        };
        verifyDigest(full.digest);
        // 编号写成数字字符串或第一次引用错误，应在当前阶段恢复，仍引用同一段真实原文。
        for (const auto* mode : {"qa-text-refs", "qa-fix-refs"}) {
            auto service = config;
            service.model = mode;
            auto fixed = analyzeBookmarks({inputs[0], inputs[1]}, options, service, cancel, [] {});
            verify(fixed.reviews[0].analysis == full.reviews[0].analysis &&
                   fixed.reviews[1].analysis == full.reviews[1].analysis && fixed.digest == full.digest,
                   "兼容引用或纠正编号后原文归属错误");
        }
        for (const auto* mode : {"qa-private-theme", "qa-rewrite-group", "qa-rewrite-borrowed", "qa-no-common-anchor", "qa-loose-review", "qa-split-difference",
                                 "qa-swap-sources", "qa-unqualified", "qa-omit-limit-accepted"}) {
            auto service = config;
            service.model = mode;
            auto corrected = analyzeBookmarks({inputs[0], inputs[1]}, options, service, cancel, [] {});
            verifyDigest(corrected.digest);
            const auto compared = corrected.digest.at("differences").at(0).at("text").get<std::string>();
            verify(compared == "材料1：" + corrected.reviews[0].analysis.at("summary").get<std::string>() + " 材料2：" +
                       corrected.reviews[1].analysis.at("summary").get<std::string>(),
                   "主结论对照丢失已核验摘要中的适用条件");
            verify(corrected.digest.dump().find("海洋环境") == std::string::npos, "共同点借用了其他来源的背景");
        }
        auto duplicateConfig = config;
        duplicateConfig.model = "qa-duplicate";
        auto duplicate = analyzeBookmarks({inputs[0], inputs[1]}, options, duplicateConfig, cancel, [] {});
        verifyDigest(duplicate.digest);
        for (const auto& review : duplicate.reviews)
            verify(review.analysis.at("points").empty() && review.analysis.at("pointQuotes").empty(),
                   "重复要点未去重");
        for (const auto* mode : {"qa-invalid-id-text", "qa-invalid-id-fraction", "qa-invalid-id-multiple",
                                 "qa-invalid-id-overflow", "qa-bad-pick", "qa-no-pick", "qa-bad-reason", "qa-bad-point", "qa-bad-summary",
                                 "qa-fabricate-folder", "qa-wrong-folder", "qa-copy", "qa-keyword", "qa-invalid-review"}) {
            auto bad = config;
            bad.model = mode;
            auto row = analyzeBookmarks({inputs[0]}, options, bad, cancel, [] {}).reviews[0];
            verify(row.analysis.at("status") == "pending" && !row.analysis.contains("summary") &&
                       row.folderID.empty() && row.newFolder.empty(), "错误引用生成了摘要或分类建议");
        }
        for (const auto* mode : {"qa-copy-point", "qa-copy-clauses", "qa-rewrite-copy", "qa-inflate-strength"}) {
            auto service = config;
            service.model = mode;
            auto row = analyzeBookmarks({inputs.front()}, options, service, cancel, [] {}).reviews.front();
            verify(row.analysis.at("status") == "complete" && row.analysis.at("points").empty() &&
                       row.analysis.at("pointQuotes").empty() && row.analysis.at("summary") != tail && row.analysis.at("summary").get<std::string>().find("主要") == std::string::npos &&
                       row.analysis.at("summaryQuotes") == Json::array({tail}),
                   "可选摘录或能改写的摘要使整篇失去有效结论");
        }
        auto wrongTopic = config;
        wrongTopic.model = "qa-unrelated-existing";
        auto travel = options;
        travel.push_back({{"id", "travel"}, {"name", "旅行"}});
        auto offTopic = analyzeBookmarks({inputs[0]}, travel, wrongTopic, cancel, [] {}).reviews[0];
        verify(offTopic.analysis.at("status") == "pending" && offTopic.folderID.empty(), "选中已有但无依据的目录");
        auto suggested = analyzeBookmarks({inputs[0]}, Json::array(), config, cancel, [] {}).reviews[0];
        verify(suggested.newFolder == "海洋科学", "拒绝了有逐字依据的新目录");
        for (const std::string mode : {"qa-fabricate-group", "qa-bad-ref", "qa-one-owner", "qa-empty-group",
                                       "qa-keyword-group", "qa-borrow-source"}) {
            auto service = config;
            service.model = mode;
            auto batch = analyzeBookmarks({inputs[0], inputs[1]}, options, service, cancel, [] {});
            if (mode != "qa-empty-group") {
                verify(!batch.digestError.empty() && !batch.digest.is_object(), "归纳展示了无依据的结论或错误来源");
            } else {
                verify(batch.digest.at("differences").empty() &&
                           (mode != "qa-empty-group" || batch.digest.at("themes").empty()), "生成了无依据的对照");
            }
        }
        verify(analyzeBookmarks({multiple}, options, config, cancel, [] {}).reviews.at(0).analysis.at("status") ==
                   "pending",
               "多网址收藏未全部读完");
        std::vector<AIChange> changes;
        for (size_t i = 0; i < inputs.size(); ++i)
            changes.push_back({inputs[i].id, inputs[i].revision, full.reviews[i].analysis});
        auto legacy = std::vector<AIChange>{changes.front()};
        legacy.front().analysis["evidenceVersion"] = 1;
        legacy.front().move = true;
        legacy.front().folderID = folderID;
        legacy.front().folderRevision = folderEntry.revision;
        blocked = false;
        try {
            vault->applyAI(legacy);
        } catch (const Fault&) {
            blocked = true;
        }
        verify(blocked && vault->detail(inputs[0].id).parent == bookmarkToolbar, "旧摘要可以直接移动收藏");
        vault->applyAI(changes);
        verify(vault->saveAIDigest(full.newDigestKey, full.digest), "跨篇归纳没有加密保存");
        verify(vault->detail(inputs[0].id).parent == bookmarkToolbar, "预览提前移动收藏");
        changes.resize(2);
        changes[0].move = true;
        changes[0].folderID = folderID;
        changes[0].folderRevision = folderEntry.revision;
        changes[1].move = true;
        changes[1].newFolder = "用户改选";
        auto stale = changes;
        vault->applyAI(changes);
        auto other = vault->detail(inputs[1].id);
        verify(vault->detail(inputs[0].id).parent == folderID && vault->detail(other.parent).title == "用户改选" &&
                   vault->detail(other.parent).parent == bookmarkToolbar,
               "批量移动错误");
        verify(other.notes == "保留手写备注" && other.analysis.at("status") == "complete", "移动覆盖用户数据");
        blocked = false;
        try {
            vault->applyAI(stale);
        } catch (const Fault&) {
            blocked = true;
        }
        verify(blocked, "旧预览覆盖新版本");
        auto restored = Vault::view(SqlVault::unlock(file, "ai-fixture-only"), root, true);
        verify(restored->detail(inputs[2].id).analysis.at("status") == "pending", "重开后待补读标记丢失");
        auto snapshot = restored->browserSnapshot();
        verify(snapshot.dump().find("bookmarkAI") == std::string::npos, "浏览器快照泄露内部摘要");
        Json reordered;
        for (const auto& row : snapshot.at("items"))
            if (row.at("id") == inputs[0].id) reordered = row;
        verify(reordered.at("parentID") == folderID, "确认的目录未进入浏览器快照");
        reordered["order"] = 900;
        reordered["title"] = "浏览器内重命名";
        restored->browserApply(Json::array({reordered}), Json::array());
        auto afterBrowser = restored->detail(inputs[0].id);
        verify(afterBrowser.notes == "保留手写备注" &&
                   afterBrowser.analysis.at("summary") == full.reviews[0].analysis.at("summary"),
               "浏览器排序或改名丢失摘要");
        checkReadingCache(*restored, inputs, options, config, full, settingsFile.replace_extension(L".digests"));
        cancel = true;
        blocked = false;
        try {
            analyzeBookmarks(inputs, options, config, cancel, [] {});
        } catch (const Fault&) {
            blocked = true;
        }
        verify(blocked, "已取消的整理继续执行");
        std::cout << "Windows AI: five providers, model lists, pagination, authentication, native completion "
                     "gates, incomplete content outside the article, verified paraphrases, per-claim quotes, common findings and different conclusions, legacy rejection, pending, multiple URLs, review, move, "
                     "conflict, four concurrent readers, cancellation, encrypted reading cache and reopen passed";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what();
        return 1;
    }
}
