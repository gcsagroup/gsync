import XCTest
@testable import PBsyncCore

final class BookmarkAITests: XCTestCase {
    private var server: Process!
    private var base = ""
    private var folder: URL!
    private var service = BookmarkAIService()

    override func setUpWithError() throws {
        folder = FileManager.default.temporaryDirectory.appendingPathComponent(UUID().uuidString)
        try FileManager.default.createDirectory(at: folder, withIntermediateDirectories: false)
        let script = URL(fileURLWithPath: #filePath).deletingLastPathComponent().deletingLastPathComponent()
            .appendingPathComponent("bookmark_ai_fixture.py")
        server = Process(); server.executableURL = URL(fileURLWithPath: "/usr/bin/env")
        server.arguments = ["python3", script.path, "--port", "0"]
        let pipe = Pipe(); server.standardOutput = pipe
        try server.run()
        let port = String(decoding: pipe.fileHandleForReading.availableData, as: UTF8.self).trimmingCharacters(in: .whitespacesAndNewlines)
        _ = try XCTUnwrap(Int(port)); base = "http://127.0.0.1:" + port
        service.endpoint = base + "/v1/chat/completions"; service.model = "qa"
    }

    override func tearDownWithError() throws {
        if server?.isRunning == true { server.terminate(); server.waitUntilExit() }
        if let folder { try FileManager.default.removeItem(at: folder) }
    }

    private func stats() async throws -> [String: Int] {
        let (data, _) = try await URLSession.shared.data(from: XCTUnwrap(URL(string: base + "/stats")))
        return try JSONDecoder().decode([String: Int].self, from: data)
    }

    private let cloudProviders: [BookmarkAIProvider] = [.openai, .claude, .gemini, .grok]

    private func native(_ provider: BookmarkAIProvider, model: String = "qa") -> BookmarkAIService {
        var value = BookmarkAIService()
        value.provider = provider
        value.endpoint = base + "/" + provider.rawValue + (provider == .gemini ? "/v1beta" : "/v1")
            + "?via=qa%2Fgateway%2Bnode"
        value.model = model
        value.secret = "fixture-provider-token"
        return value
    }

    func testLegacySettingsAndEndpointShortcuts() throws {
        let legacy = Data(#"{"endpoint":"http://127.0.0.1:8000/v1","model":"saved","secret":"test-only"}"#.utf8)
        let loaded = try JSONDecoder().decode(BookmarkAIService.self, from: legacy)
        XCTAssertEqual(loaded.provider, .custom)
        XCTAssertEqual(loaded.endpoint, "http://127.0.0.1:8000/v1")
        XCTAssertEqual(loaded.model, "saved"); XCTAssertEqual(loaded.secret, "test-only")
        for provider in BookmarkAIProvider.allCases {
            var value = native(provider)
            let encoded = try JSONEncoder().encode(value)
            XCTAssertEqual(try JSONDecoder().decode(BookmarkAIService.self, from: encoded).provider, provider)
            let path = provider == .claude ? "/v1/messages" : provider == .gemini ? "/v1beta/models" : "/v1/chat/completions"
            value.endpoint = base
            XCTAssertEqual(try value.validatedEndpoint().absoluteString, base + path)
            value.endpoint = base + "/proxy/"
            XCTAssertEqual(try value.validatedEndpoint().absoluteString, base + "/proxy" + path)
        }
        var custom = service
        custom.endpoint = base + "/manual/deployment"
        XCTAssertEqual(try custom.validatedEndpoint().absoluteString, custom.endpoint)
        var google = native(.gemini)
        google.endpoint = base + "/gateway/v1beta/models/old-model:generateContent"
        XCTAssertEqual(try google.validatedEndpoint().absoluteString, base + "/gateway/v1beta/models")
    }

    func testCustomVersionOnlyAddressLoadsAndGenerates() async throws {
        service.endpoint = base + "/v1"
        let models = try await BookmarkAI.availableModels(service: service)
        XCTAssertEqual(models, ["qa-original", "qa-updated"])
        try await BookmarkAI.testConnection(service: service)
        let counts = try await stats()
        XCTAssertEqual(counts["/v1/models"], 1); XCTAssertEqual(counts["evidence"], 1)
    }

    func testOpenAIModeWithLocalVersionOnlyAddressUsesSameSchemaAndFallback() async throws {
        service.provider = .openai; service.endpoint = base + "/v1"
        let models = try await BookmarkAI.availableModels(service: service)
        XCTAssertEqual(models, ["qa-original", "qa-updated"])
        for model in ["qa-format-required", "qa-format-object-only", "qa-format-422"] {
            service.model = model
            try await BookmarkAI.testConnection(service: service)
        }
        let counts = try await stats()
        XCTAssertEqual(counts["qa-format-required/schema"], 1); XCTAssertNil(counts["qa-format-required/structured"])
        XCTAssertEqual(counts["qa-format-object-only/structured"], 1); XCTAssertNil(counts["qa-format-object-only/plain"])
        XCTAssertEqual(counts["qa-format-422/plain"], 1); XCTAssertEqual(counts["evidence"], 3)
    }

    func testProviderModelListsPaginateAndCheckCredentialsWithoutModel() async throws {
        for provider in cloudProviders {
            var value = native(provider, model: "")
            let models = try await BookmarkAI.availableModels(service: value)
            XCTAssertEqual(models, ["qa-a", "qa-z"], provider.rawValue)
            if provider == .claude || provider == .gemini {
                value.endpoint += "&case=repeat"
                do {
                    _ = try await BookmarkAI.availableModels(service: value)
                    XCTFail("重复分页游标不得当作完整列表")
                } catch { XCTAssertTrue(error.localizedDescription.contains("分页")) }
            }
            value = native(provider); value.secret = "wrong-test-token"
            do {
                _ = try await BookmarkAI.availableModels(service: value)
                XCTFail("错误的模型列表凭据不应通过")
            } catch { XCTAssertTrue(error.localizedDescription.contains("401")) }
            do {
                try await BookmarkAI.testConnection(service: value)
                XCTFail("错误的生成接口凭据不应通过")
            } catch { XCTAssertTrue(error.localizedDescription.contains("401")) }
        }
    }

    func testEveryProviderReadsFullArticleAndSummarizesOnlyCompletedSources() async throws {
        let folder = AIFolder(id: UUID(), name: "海洋科学")
        for provider in cloudProviders {
            let value = native(provider, model: provider == .gemini ? "models/qa" : "qa")
            try await BookmarkAI.testConnection(service: value)
            let result = try await BookmarkAI.analyze(urls: [base + "/long"], folders: [folder], service: value)
            XCTAssertEqual(UUID(uuidString: result.folderId), folder.id, provider.rawValue)
            XCTAssertTrue(result.summary.contains("潮汐"), provider.rawValue)
            let source = try XCTUnwrap(AIReportSource(id: UUID(), record: .init(classification: result)))
            let report = try await BookmarkAI.summarize([source], service: value)
            XCTAssertEqual(report.themes.first?.sources, [source.id], provider.rawValue)
            let counts = try await stats()
            let posts = counts["post/" + provider.rawValue]
            do {
                _ = try await BookmarkAI.analyze(urls: [base + "/long", base + "/broken"], folders: [], service: value)
                XCTFail("有一篇正文未读完时不得调用模型")
            } catch { XCTAssertTrue(error is PBError) }
            let after = try await stats()
            XCTAssertEqual(after["post/" + provider.rawValue], posts)
        }
    }

    func testEveryProviderRejectsBlockedTruncatedAndRedirectedResponses() async throws {
        for provider in cloudProviders {
            for model in ["qa-blocked", "qa-truncated", "qa-redirect"] {
                do {
                    _ = try await BookmarkAI.analyze(urls: [base + "/long"], folders: [], service: native(provider, model: model))
                    XCTFail("截断、过滤或跳转的回复不得进入分类")
                } catch {
                    if model == "qa-redirect" { XCTAssertTrue(error.localizedDescription.contains("307")) }
                    else { XCTAssertTrue(error is PBError) }
                }
            }
            var value = native(provider)
            value.endpoint += "&case=redirect"
            do {
                _ = try await BookmarkAI.availableModels(service: value)
                XCTFail("列表请求不应跟随重定向")
            } catch { XCTAssertTrue(error.localizedDescription.contains("302")) }
        }
        for model in ["../qa", "qa:generateContent?key=x", "models/%2Fqa", "https://other.invalid"] {
            do {
                try await BookmarkAI.testConnection(service: native(.gemini, model: model))
                XCTFail("模型名不能改变请求路径或查询参数")
            } catch { XCTAssertTrue(error.localizedDescription.contains("模型名称")) }
        }
        let counts = try await stats()
        XCTAssertNil(counts["classify"]); XCTAssertNil(counts["group"])
        XCTAssertNil(counts["/redirected-model-list"])
    }

    func testAvailableModelsUsesGatewayPathQueryAndKeyWithoutModelName() async throws {
        service.model = ""
        service.secret = "fixture-model-list-token"
        service.endpoint = base + "/gateway/tenant/v1/chat/completions?deployment=test%2Fsample&revision=2"
        let models = try await BookmarkAI.availableModels(service: service)
        XCTAssertEqual(models, ["qa-original", "qa-updated"])
        let counts = try await stats()
        XCTAssertEqual(counts["/gateway/tenant/v1/models"], 1)
        XCTAssertNil(counts["evidence"])
    }

    func testAvailableModelsDistinguishesEmptyListErrorsAndRedirects() async throws {
        service.model = ""
        let endpoint = base + "/v1/chat/completions"
        service.endpoint = endpoint + "?case=empty"
        let models = try await BookmarkAI.availableModels(service: service)
        XCTAssertTrue(models.isEmpty)

        for query in ["malformed", "unauthorized", "redirect"] {
            service.endpoint = endpoint + "?case=" + query
            do {
                _ = try await BookmarkAI.availableModels(service: service)
                XCTFail("模型列表无效或发生跳转时应报错")
            } catch {
                if query == "unauthorized" { XCTAssertTrue(error.localizedDescription.contains("401")) }
            }
        }
        let counts = try await stats()
        XCTAssertEqual(counts["/v1/models"], 4)
        XCTAssertNil(counts["/redirected-model-list"])
    }

    func testConnectionChecksConfiguredEndpointWithoutReadingBookmarks() async throws {
        service.model = "qa-format-required"
        try await BookmarkAI.testConnection(service: service)
        let counts = try await stats()
        XCTAssertEqual(counts["evidence"], 1)
        XCTAssertEqual(counts["qa-format-required/schema"], 1)
        XCTAssertEqual(Set(counts.keys), Set(["evidence", "/stats", "qa-format-required/schema"]))

        service.endpoint = base + "/wrong-endpoint"
        do {
            try await BookmarkAI.testConnection(service: service)
            XCTFail("未能调用配置的模型接口时应显示失败")
        } catch {
            XCTAssertTrue(error.localizedDescription.contains("404"))
        }
    }

    func testLocalConnectionFallsBackOnlyOnUnsupportedFormats() async throws {
        for status in [400, 422] {
            service.model = "qa-format-\(status)"
            try await BookmarkAI.testConnection(service: service)
            let counts = try await stats()
            XCTAssertEqual(counts[service.model + "/schema"], 1)
            XCTAssertEqual(counts[service.model + "/structured"], 1)
            XCTAssertEqual(counts[service.model + "/plain"], 1)
        }
    }

    func testLocalSchemaMatchesEachStageAndEchoCannotComplete() async throws {
        service.model = "qa-format-required"
        let result = try await BookmarkAI.analyze(urls: [base + "/long"], folders: [], service: service)
        let source = try XCTUnwrap(AIReportSource(id: UUID(), record: .init(classification: result)))
        let report = try await BookmarkAI.summarize([source], service: service)
        XCTAssertEqual(report.themes.first?.sources, [source.id])
        service.model = "qa-format-echo"
        do {
            try await BookmarkAI.testConnection(service: service)
            XCTFail("正常结束但只复述输入的响应不应被当作有效结果")
        } catch { XCTAssertTrue(error is PBError) }
        service.model = "qa-format-object-only"
        try await BookmarkAI.testConnection(service: service)
        let counts = try await stats()
        XCTAssertEqual(counts["qa-format-echo/schema"], 1); XCTAssertNil(counts["qa-format-echo/structured"])
        XCTAssertEqual(counts["qa-format-object-only/schema"], 1)
        XCTAssertEqual(counts["qa-format-object-only/structured"], 1); XCTAssertNil(counts["qa-format-object-only/plain"])
    }

    func testLocalConnectionDoesNotRetryAuthenticationErrors() async throws {
        for status in [401, 403] {
            service.model = "qa-format-\(status)"
            do {
                try await BookmarkAI.testConnection(service: service)
                XCTFail("鉴权失败时应显示服务返回的错误")
            } catch {
                XCTAssertTrue(error.localizedDescription.contains(String(status)))
            }
            let counts = try await stats()
            XCTAssertEqual(counts[service.model + "/schema"], 1)
            XCTAssertNil(counts[service.model + "/structured"])
            XCTAssertNil(counts[service.model + "/plain"])
            XCTAssertNil(counts["evidence"])
        }
    }

    func testReadsLastPageAndSegmentBeforeClassifyingAndCitesEveryReportSource() async throws {
        let folder = AIFolder(id: UUID(), name: "科学 / 海洋")
        let result = try await BookmarkAI.analyze(urls: [base + "/long"], folders: [folder], service: service)
        XCTAssertTrue(result.summary.contains("潮汐")); XCTAssertFalse(result.summary.contains("旅行"))
        XCTAssertEqual(UUID(uuidString: result.folderId), folder.id)
        let counts = try await stats()
        XCTAssertGreaterThanOrEqual(counts["evidence"] ?? 0, 3)
        XCTAssertEqual(counts["/tail"], 1)
        XCTAssertEqual(counts["classify"], 1)
        let other = try await BookmarkAI.analyze(urls: [base + "/second"], folders: [], service: service)
        XCTAssertEqual(other.newFolder, "盐度")
        let firstSource = try XCTUnwrap(AIReportSource(id: UUID(), record: .init(classification: result)))
        let secondSource = try XCTUnwrap(AIReportSource(id: UUID(), record: .init(classification: other)))
        let report = try await BookmarkAI.summarize([firstSource, secondSource], service: service)
        XCTAssertEqual(Set(report.differences.first?.sources ?? []), Set([firstSource.id, secondSource.id]))
    }

    func testBadSelectionsOrInventedFolderYieldNoClassification() async throws {
        for model in ["qa-bad-pick", "qa-no-pick", "qa-bad-point", "qa-bad-reason", "qa-bad-summary",
                      "qa-fabricate-folder", "qa-hidden-folder", "qa-wrong-folder"] {
            service.model = model
            do {
                _ = try await BookmarkAI.analyze(urls: [base + "/long"], folders: [], service: service)
                XCTFail("存在无效引用或编造目录时不能产生结果 " + model)
            } catch { XCTAssertTrue(error is PBError) }
        }
        let counts = try await stats()
        XCTAssertEqual(counts["classify"], 6, "分段选择无效的两次请求不进入分类，摘要修订保留原分类引用")
        XCTAssertNil(counts["group"])
    }

    func testCopiedTextKeywordsAndUnsupportedExistingFoldersCannotBecomeResults() async throws {
        let folders = [AIFolder(id: UUID(), name: "旅行"), AIFolder(id: UUID(), name: "海洋科学")]
        for model in ["qa-copy", "qa-keyword", "qa-unrelated-existing", "qa-invalid-review", "qa-persist-strength"] {
            service.model = model
            do {
                _ = try await BookmarkAI.analyze(urls: [base + "/long"], folders: folders, service: service)
                XCTFail("原句、主题词或没有依据的分类不得通过 " + model)
            } catch { XCTAssertTrue(error is PBError) }
        }
    }

    func testRewritesCopiedSummaryOnceAndOmitsOptionalExcerpt() async throws {
        service.model = "qa-rewrite-copy"
        let result = try await BookmarkAI.analyze(urls: [base + "/long"], folders: [], service: service)
        XCTAssertTrue(result.summary.contains("潮汐"))
        let counts = try await stats()
        XCTAssertEqual(counts["classify"], 1)
        XCTAssertEqual(counts["rewrite"], 1)
        XCTAssertEqual(counts["review"], 2)
        service.model = "qa-inflate-strength"
        let calibrated = try await BookmarkAI.analyze(urls: [base + "/long"], folders: [], service: service)
        XCTAssertTrue(calibrated.summary.contains("潮汐"))
        XCTAssertFalse(calibrated.summary.contains("主要"))
        service.model = "qa-copy-point"
        let clean = try await BookmarkAI.analyze(urls: [base + "/long"], folders: [], service: service)
        XCTAssertEqual(clean.points, [])
        XCTAssertEqual(clean.pointQuotes, [])
        service.model = "qa-copy-clauses"
        let stitched = try await BookmarkAI.analyze(urls: [base + "/long"], folders: [], service: service)
        XCTAssertEqual(stitched.points, [], "其他段落中照录的半句用逗号拼接，也不能当作独立要点")
        XCTAssertEqual(stitched.pointQuotes, [])
    }

    func testIdenticalSentencesOnlyAppearOnceAsKeyPoint() async throws {
        service.model = "qa-repeat-points"
        let result = try await BookmarkAI.analyze(urls: [base + "/long"], folders: [], service: service)
        XCTAssertEqual(result.points, ["这组水温及盐度的逐日读数来自合成样本。"])
        XCTAssertEqual(result.pointQuotes, [["观测员逐日记录水温与盐度，所有读数均为本次合成样本。"]])
    }

    func testReportUsesOnlyCitedPassagesAndTheirTrueOwners() async throws {
        let tail = "潮汐末段：复核后的真正结论是潮汐驱动盐度变化，研究主题属于海洋科学。"
        let second = "对照站点的观测显示，暴雨排水影响盐度超过潮汐。结论取决于站点与观测期。"
        let firstResult = try await BookmarkAI.analyze(urls: [base + "/long"], folders: [], service: service)
        let secondResult = try await BookmarkAI.analyze(urls: [base + "/second"], folders: [], service: service)
        XCTAssertEqual(firstResult.summaryQuotes, [tail]); XCTAssertEqual(secondResult.summaryQuotes, [second])
        XCTAssertNotEqual(firstResult.summary, tail); XCTAssertNotEqual(secondResult.summary, second)
        XCTAssertEqual(secondResult.reason, second)
        let a = try XCTUnwrap(AIReportSource(id: UUID(), record: .init(classification: firstResult)))
        let b = try XCTUnwrap(AIReportSource(id: UUID(), record: .init(classification: secondResult)))
        let report = try await BookmarkAI.summarize([a, b], service: service)
        XCTAssertTrue(report.themes.first?.topic?.contains("哪些因素") == true)
        XCTAssertTrue(report.differences.first?.topic?.contains("暴雨排水对盐度的作用强于潮汐") == true)
        XCTAssertTrue(report.differences.first?.topic?.contains("观测地点和时段") == true)
        for line in report.themes + report.differences {
            XCTAssertEqual(Dictionary(uniqueKeysWithValues: line.citations.map { ($0.source, $0.text) }), [a.id: tail, b.id: second])
            XCTAssertEqual(line.citations.map(\.sourceNumber), [1, 2])
        }
        service.model = "qa-rewrite-group"
        let corrected = try await BookmarkAI.summarize([a, b], service: service)
        XCTAssertTrue(corrected.themes.first?.topic?.contains("哪些因素") == true)
        service.model = "qa-rewrite-borrowed"
        let shared = try await BookmarkAI.summarize([a, b], service: service)
        XCTAssertFalse(shared.themes.contains { $0.text.contains("海洋环境") })
        service.model = "qa-loose-review"
        let anchored = try await BookmarkAI.summarize([a, b], service: service)
        XCTAssertTrue(anchored.themes.first?.topic?.contains("盐度") == true)
        XCTAssertFalse(anchored.themes.contains { ($0.topic ?? "").contains("河口") })
        service.model = "qa-split-difference"
        let combined = try await BookmarkAI.summarize([a, b], service: service)
        XCTAssertEqual(combined.differences.count, 1)
        XCTAssertEqual(Set(combined.differences[0].sources), Set([a.id, b.id]))
        XCTAssertTrue(combined.differences[0].topic?.contains("观测地点和时段") == true)
        service.model = "qa-private-theme"
        let publicThemes = try await BookmarkAI.summarize([a, b], service: service)
        XCTAssertEqual(publicThemes.themes.count, 1)
        XCTAssertEqual(publicThemes.differences.count, 1)
        for model in ["qa-omit-limit-accepted", "qa-swap-sources", "qa-unqualified"] {
            service.model = model
            let main = try await BookmarkAI.summarize([a, b], service: service)
            let comparison = try XCTUnwrap(main.differences.first)
            XCTAssertEqual(comparison.topic, "材料1：" + a.summary + " 材料2：" + b.summary)
            XCTAssertTrue(comparison.topic?.contains("给定的观测地点和时段内") == true)
        }
        for model in ["qa-fabricate-group", "qa-bad-ref", "qa-one-owner",
                      "qa-keyword-group", "qa-invalid-review", "qa-borrow-source", "qa-wrong-relation", "qa-swap-detail"] {
            service.model = model
            do {
                _ = try await BookmarkAI.summarize([a, b], service: service)
                XCTFail("错引来源、引文不支持结论或关键词不得生成归纳 " + model)
            } catch { XCTAssertTrue(error is PBError) }
        }
        service.model = "qa-empty-group"
        let empty = try await BookmarkAI.summarize([a, b], service: service)
        XCTAssertTrue(empty.themes.isEmpty); XCTAssertTrue(empty.differences.isEmpty)
    }

    func testCrossLanguageThemeWithoutSharedLiteralStillHasSeparateEvidenceFromEachArticle() async throws {
        service.model = "qa-no-common-anchor"
        let folder = AIFolder(id: UUID(), name: "海洋科学")
        var sources = [AIReportSource]()
        for article in ["/long", "/second-en"] {
            let result = try await BookmarkAI.analyze(urls: [base + article], folders: [folder], service: service)
            sources.append(try XCTUnwrap(AIReportSource(id: UUID(), record: .init(classification: result))))
        }
        let report = try await BookmarkAI.summarize(sources, service: service)
        let line = try XCTUnwrap(report.themes.first)
        XCTAssertTrue(line.topic?.contains("哪些因素") == true)
        XCTAssertTrue(line.citations.contains { $0.text.contains("潮汐") })
        XCTAssertTrue(line.citations.contains { $0.text.contains("tides") })
    }

    func testLegacyExcerptsAndUnattachedClaimsRequireNewAnalysis() throws {
        var item = Item(kind: .bookmark, title: "旧摘录", urls: [base + "/long"])
        var fields: [String: Any] = ["status": "complete", "urls": item.urls, "evidenceVersion": 1,
                                     "summary": "旧的原文摘录", "points": ["摘录"]]
        item.fields[BookmarkAIRecord.field] = String(decoding: try JSONSerialization.data(withJSONObject: fields), as: UTF8.self)
        let legacy = try XCTUnwrap(BookmarkAIRecord.current(in: item))
        XCTAssertEqual(legacy.status, .pending)
        XCTAssertTrue(legacy.reason?.contains("摘录") == true)
        XCTAssertNil(AIReportSource(id: item.id, record: legacy))
        fields["evidenceVersion"] = 2
        fields["summaryQuotes"] = ["所引原文"]
        fields["pointQuotes"] = [[String]]()
        item.fields[BookmarkAIRecord.field] = String(decoding: try JSONSerialization.data(withJSONObject: fields), as: UTF8.self)
        XCTAssertNil(BookmarkAIRecord.current(in: item))
    }

    func testLegacySummaryStaysInHistoryButCannotBeDisplayedMovedOrSummarized() async throws {
        let file = folder.appendingPathComponent("旧收藏.pbsync")
        let (store, _) = try VaultStore.create(fileURL: file, name: "收藏", kind: .bookmarks, password: "synthetic-local-only", deviceID: UUID())
        try await store.unlock(password: "synthetic-local-only")
        var item = Item(kind: .bookmark, title: "旧收藏", urls: [base + "/long"])
        let legacy: [String: Any] = ["status": "complete", "urls": item.urls, "summary": "旧的推断", "points": ["近岸水域"]]
        let raw = try JSONSerialization.data(withJSONObject: legacy)
        item.fields[BookmarkAIRecord.field] = String(decoding: raw, as: UTF8.self)
        let revision = try await store.save(item)
        let record = try XCTUnwrap(BookmarkAIRecord.current(in: item))
        XCTAssertEqual(record.status, .pending); XCTAssertNil(record.summary); XCTAssertNil(record.points)
        XCTAssertNil(AIReportSource(id: item.id, record: record))
        do {
            try await store.applyBookmarkMoves([.init(itemID: item.id, revision: revision.id, destination: .new("旧建议"))])
            XCTFail("旧版未验证的记录不能移动")
        } catch { XCTAssertEqual(error as? PBError, .conflict) }
        let before = try await store.snapshot()
        XCTAssertEqual(before.current[item.id]?.item.fields[BookmarkAIRecord.field], item.fields[BookmarkAIRecord.field])
        let verified = try await BookmarkAI.analyze(urls: item.urls, folders: [], service: service)
        let fresh = BookmarkAIRecord(classification: verified)
        XCTAssertEqual(fresh.evidenceVersion, 2)
        _ = try await store.saveBookmarkAnalysis(fresh, itemID: item.id, expected: revision.id)
        let after = try await store.snapshot()
        let current = try XCTUnwrap(after.current[item.id]?.item)
        let renewed = try XCTUnwrap(BookmarkAIRecord.current(in: current))
        XCTAssertNotNil(AIReportSource(id: item.id, record: renewed))
        XCTAssertEqual(renewed.summary, verified.summary)
        await store.lock()
    }

    func testTruncatedSegmentCannotProduceSummaryOrClassification() async throws {
        service.model = "qa-truncated"
        do {
            _ = try await BookmarkAI.analyze(urls: [base + "/long"], folders: [], service: service)
            XCTFail("某段模型回复被截断时，不能生成摘要或分类")
        } catch { XCTAssertTrue(error is PBError) }
        let counts = try await stats()
        XCTAssertEqual(counts["evidence"], 2)
        XCTAssertNil(counts["classify"])
        XCTAssertNil(counts["group"])
    }

    func testUnreadablePagesAndIncompleteMultipleURLsNeverCallModel() async throws {
        for addresses in [["/broken"], ["/gate"], ["/empty"], ["/long", "/broken"]] {
            do {
                _ = try await BookmarkAI.analyze(urls: addresses.map { base + $0 }, folders: [], service: service)
                XCTFail("不完整的正文不能分类")
            } catch { XCTAssertTrue(error is PBError) }
        }
        let counts = try await stats()
        XCTAssertNil(counts["classify"]); XCTAssertNil(counts["evidence"])
        XCTAssertEqual(counts["/missing"], 2)
    }

    func testEncryptedMetadataStalePreviewAtomicMovesAndOldURLProtection() async throws {
        let file = folder.appendingPathComponent("收藏夹.pbsync")
        let (store, _) = try VaultStore.create(fileURL: file, name: "收藏", kind: .bookmarks, password: "only-for-local-test", deviceID: UUID())
        try await store.unlock(password: "only-for-local-test")
        let first = Item(kind: .bookmark, title: "同名", urls: [base + "/long"], notes: "保留手写备注")
        let second = Item(kind: .bookmark, title: "同名", urls: [base + "/second"])
        let pending = Item(kind: .bookmark, title: "未读", urls: [base + "/gate"])
        let firstRev = try await store.save(first), secondRev = try await store.save(second), pendingRev = try await store.save(pending)
        let firstAnalysis = try await BookmarkAI.analyze(urls: first.urls, folders: [], service: service)
        let secondAnalysis = try await BookmarkAI.analyze(urls: second.urls, folders: [], service: service)
        let firstID = try await store.saveBookmarkAnalysis(.init(classification: firstAnalysis), itemID: first.id, expected: firstRev.id)
        let secondID = try await store.saveBookmarkAnalysis(.init(classification: secondAnalysis), itemID: second.id, expected: secondRev.id)
        let pendingID = try await store.saveBookmarkAnalysis(.init(urls: pending.urls, reason: "需要登录"), itemID: pending.id, expected: pendingRev.id)
        let move = AIBookmarkMove(itemID: first.id, revision: firstID, destination: .new("海洋"))
        do {
            try await store.applyBookmarkMoves([move, .init(itemID: pending.id, revision: pendingID, destination: .new("失败"))])
            XCTFail("待补读条目不能移动")
        } catch { XCTAssertEqual(error as? PBError, .conflict) }
        var snapshot = try await store.snapshot()
        XCTAssertFalse(snapshot.items.contains { $0.kind == .folder })
        XCTAssertNil(snapshot.current[first.id]?.item.parentID)
        try await store.applyBookmarkMoves([move, .init(itemID: second.id, revision: secondID, destination: .new("海洋"))])
        snapshot = try await store.snapshot()
        let moved = try XCTUnwrap(snapshot.current[first.id]?.item)
        XCTAssertEqual(snapshot.items.filter { $0.kind == .folder }.count, 1)
        XCTAssertEqual(moved.parentID, snapshot.current[second.id]?.item.parentID)
        XCTAssertEqual(moved.notes, first.notes)
        XCTAssertFalse(String(decoding: try Data(contentsOf: file), as: UTF8.self).contains(firstAnalysis.summary))
        do { try await store.applyBookmarkMoves([move]); XCTFail("已提交的旧建议不能再次写入") }
        catch { XCTAssertEqual(error as? PBError, .conflict) }
        let directory = folder.appendingPathComponent("remote", isDirectory: true)
        try SafeFile.privateDirectory(directory)
        let storage = FolderStorage(directory: directory)
        _ = try await store.synchronize(with: storage)
        let peer = try await VaultStore.connect(storage: storage, fileURL: folder.appendingPathComponent("peer.pbsync"),
                                                password: "only-for-local-test", deviceID: UUID())
        let reopened = try await peer.snapshot()
        XCTAssertEqual(reopened.current[first.id]?.item, moved)
        XCTAssertEqual(reopened.current[pending.id]?.item.fields[BookmarkAIRecord.field],
                       snapshot.current[pending.id]?.item.fields[BookmarkAIRecord.field])
        await peer.lock()
        var edited = moved; edited.urls = [base + "/empty"]
        XCTAssertNil(BookmarkAIRecord.current(in: edited))
        await store.lock()
        do { try await store.applyBookmarkMoves([move]); XCTFail("锁定后不能应用") }
        catch { XCTAssertEqual(error as? PBError, .locked) }
    }
}
