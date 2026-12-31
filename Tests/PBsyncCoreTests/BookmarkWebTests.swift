// 额度测试只用合成字节数，其余网页导出测试使用本机测试服务。
#if os(macOS)
import XCTest
import PDFKit
@testable import PBsyncCore

private actor PageResults {
    var rows: [String: String] = [:]
    var reports: [String: WebExportResult] = [:]
    func recordReport(_ row: WebBookmark, _ result: WebExportResult) { reports[row.id] = result }
    func record(_ row: WebBookmark, _ status: String) { rows[row.id] = status }
}

final class ArchiveResourceBudgetTests: XCTestCase {
    // 最后一批必须共享剩余额度。即使四个任务同时达到单文件上限，也不会多分配可保存的正文。
    func testConcurrentReservationAndLastFile() {
        let mib = 1024 * 1024
        var budget = ArchiveResourceBudget()
        XCTAssertEqual(budget.nextBatch.count, 4)
        for _ in 0..<4 { budget.consume(6 * mib) }
        XCTAssertEqual(budget.remaining, 8 * mib)
        XCTAssertEqual(budget.nextBatch.count, 1)
        XCTAssertEqual(budget.nextBatch.limit, 6 * mib)
        budget.consume(6 * mib)
        XCTAssertEqual(budget.nextBatch.limit, 2 * mib)
        budget.consume(2 * mib)
        XCTAssertEqual(budget.nextBatch.count, 0)
        XCTAssertEqual(budget.nextBatch.limit, 0)
    }

    // 声明超限未开始读取时不扣额度，中断的部分正文照计，最后一次读取允许一个探测字节。
    func testPartialFailuresAndProbe() {
        var budget = ArchiveResourceBudget()
        budget.consume(0)
        XCTAssertEqual(budget.remaining, 32 * 1024 * 1024)
        while budget.remaining > 0 {
            let batch = budget.nextBatch
            XCTAssertTrue((1...4).contains(batch.count))
            XCTAssertGreaterThan(batch.limit, 0)
            XCTAssertLessThanOrEqual(batch.count * batch.limit, budget.remaining)
            budget.consume(min(345_671, budget.remaining + 1))
        }
        XCTAssertEqual(budget.remaining, 0)
    }
}

final class BookmarkWebTests: XCTestCase {
    private var server: Process!
    private var base = ""
    private var folder: URL!

    override func setUpWithError() throws {
        folder = FileManager.default.temporaryDirectory.appendingPathComponent(UUID().uuidString)
        try FileManager.default.createDirectory(at: folder, withIntermediateDirectories: false)
        server = Process()
        let root = URL(fileURLWithPath: #filePath).deletingLastPathComponent().deletingLastPathComponent()
        server.executableURL = URL(fileURLWithPath: "/usr/bin/env")
        server.arguments = ["python3", root.appendingPathComponent("bookmark_web_fixture.py").path]
        let output = Pipe(); server.standardOutput = output
        try server.run()
        let port = String(decoding: output.fileHandleForReading.availableData, as: UTF8.self).trimmingCharacters(in: .whitespacesAndNewlines)
        XCTAssertNotNil(Int(port)); base = "http://127.0.0.1:" + port
    }
    override func tearDownWithError() throws {
        if server?.isRunning == true { server.terminate(); server.waitUntilExit() }
        try FileManager.default.removeItem(at: folder)
    }
    private func run(_ paths: [String], action: WebAction = .check) async -> [String: String] {
        let rows = paths.map { WebBookmark(id: $0, title: "同名/测试", address: $0.hasPrefix("/") ? base + $0 : $0) }
        let results = PageResults()
        await BookmarkWeb.run(rows, action: action, directory: folder) { await results.record($0, $1) }
        return await results.rows
    }
    func testUnusedQuartzFontObjectChangesOnlyInGeneratedIndex() {
        let before = "%PDF-1.3\nstream\n0000000000 00000 n \nendstream\n"
        let after = "\ntrailer\n<< /Size 2 >>\nstartxref\n" + String(before.utf8.count) + "\n%%EOF\n"
        let table = "xref\n0 2\n0000000000 65535 f \n0000000000 00000 n "
        let file = Data((before + table + after).utf8)
        let expected = before + table.replacingOccurrences(of: "00000 n ", with: "65535 f ") + after
        XCTAssertEqual(BookmarkWeb.markUnusedQuartzObjects(in: file), Data(expected.utf8))
    }
    private func detailed(_ paths: [String], action: WebAction) async -> [String: WebExportResult] {
        let rows = paths.map { WebBookmark(id: $0, title: "同名/测试", address: base + $0) }
        let store = PageResults()
        await BookmarkWeb.runReporting(rows, action: action, directory: folder) { await store.recordReport($0, $1) }
        return await store.reports
    }

    func testResourceFailuresKeepTheirOriginalReasons() async throws {
        let reports = await detailed(["/resource-errors"], action: .html)
        let result = try XCTUnwrap(reports["/resource-errors"])
        let rows = Dictionary(uniqueKeysWithValues: result.issues.map { ($0.url, $0) })
        XCTAssertEqual(rows.count, 5)
        // 保留原始诊断用于核对，界面只显示用户能理解的原因。
        XCTAssertEqual(rows[base + "/403"]?.reason, "HTTP 403 · 访问受限")
        XCTAssertEqual(rows[base + "/403"]?.explanation, "访问受限")
        XCTAssertEqual(rows[base + "/static/css/main.css"]?.explanation, "无法识别这个文件的格式")
        XCTAssertEqual(rows[base + "/410"]?.reason, "HTTP 410 · 资源不存在")
        XCTAssertEqual(rows[base + "/500"]?.reason, "HTTP 500 · 服务器出错")
        XCTAssertEqual(rows[base + "/static/css/main.css"]?.reason, "不支持此资源的响应类型（text/css）")
        XCTAssertEqual(rows[base + "/empty-asset"]?.reason, "服务器返回空内容")
        XCTAssertEqual(rows[base + "/403"]?.name, "图片 · 插图𠮷野")
    }

    func testOnlyResourcesUsedByExportAreReported() async throws {
        for action in [WebAction.html, .pdf, .md] {
            let rows = await detailed(["/style-use", "/missing-picture"], action: action)
            let expected = action == .md ? ["shared"] : ["active", "active-font", "active-sheet", "pseudo", "screen-one", "shared"]
            let style = try XCTUnwrap(rows["/style-use"])
            XCTAssertTrue(style.usageChecked)
            XCTAssertEqual(style.issues.map(\.url).sorted(), expected.map { base + "/bad/" + $0 })
            XCTAssertTrue(style.issues.allSatisfy { $0.reason == "HTTP 404 · 资源不存在" })
            XCTAssertTrue(style.status.contains("有 \(expected.count) 项未能保存"))
            let missing = try XCTUnwrap(rows["/missing-picture"])
            XCTAssertEqual(missing.issues.map(\.name), ["图片 · missing"])
            XCTAssertEqual(missing.issues.map(\.url), [base + "/404"])
            XCTAssertEqual(missing.issues.map(\.reason), ["HTTP 404 · 资源不存在"])
            XCTAssertTrue(missing.summary.hasPrefix("已保存 · "))
            if action == .html {
                let html = try String(contentsOf: folder.appendingPathComponent("1-同名_测试.html"), encoding: .utf8)
                for marker in ["pb-asset://", "pbArchiveUsage", "127.0.0.1:1/", "<script"] {
                    XCTAssertFalse(html.contains(marker))
                }
            }
        }
    }
    func testEveryBookmarkAddressHasASeparateSelection() {
        var item = Item(kind: .bookmark, title: "多个地址")
        item.urls = ["https://example.com/1", "https://example.com/2"]
        let rows = WebBookmark.list([item, Item(kind: .folder, title: "目录"), Item(kind: .login, title: "登录")])
        XCTAssertEqual(rows.map(\.address), item.urls)
        XCTAssertEqual(Set(rows.map(\.id)).count, 2)
    }
    func testValidityAndConcurrency() async throws {
        let paths = (0..<12).map { "/concurrent/\($0)" } + ["/head", "/redirect", "/404", "/410", "/401", "/403", "/429", "/500", "file:///tmp/book", "https://user:pass@localhost/"]
        let results = await run(paths)
        XCTAssertEqual(results.count, paths.count)
        XCTAssertEqual(results["/head"], "可访问")
        XCTAssertEqual(results["/redirect"], "可访问")
        for (path, status) in [("/404", "链接失效"), ("/410", "链接失效"), ("/401", "访问受限"), ("/403", "访问受限"), ("/429", "请求受限"), ("/500", "网站暂时出错")] {
            XCTAssertTrue(results[path]?.hasPrefix(status) == true)
        }
        XCTAssertEqual(results["file:///tmp/book"], "不支持此网址")
        XCTAssertEqual(results["https://user:pass@localhost/"], "不支持此网址")
        let (data, _) = try await URLSession.shared.data(from: XCTUnwrap(URL(string: base + "/stats")))
        let stats = try JSONDecoder().decode([String:Int].self, from: data)
        XCTAssertEqual(stats["peak"], 4)
    }
    func testThreeReadableFormatsAndPerItemFailures() async throws {
        for action in [WebAction.md, .html, .pdf] {
            let result = await run(["/redirect", "/plain", "/empty", "/binary", "/oversize", "/404"], action: action)
            XCTAssertTrue(result["/redirect"]?.hasPrefix("已保存") == true)
            XCTAssertTrue(result["/plain"]?.hasPrefix("已保存") == true)
            XCTAssertEqual(result["/empty"], "没有找到可保存的正文")
            XCTAssertEqual(result["/oversize"], "网页超过 2 MB")
            XCTAssertTrue(result["/binary"]?.contains("类型") == true)
            let file = folder.appendingPathComponent("1-同名_测试." + action.rawValue)
            var body: String
            if action == .pdf {
                let pdf = try XCTUnwrap(PDFDocument(url: file))
                XCTAssertGreaterThan(pdf.pageCount, 1)
                body = try XCTUnwrap(pdf.string).precomposedStringWithCompatibilityMapping
            } else { body = try String(contentsOf: file, encoding: .utf8) }
            XCTAssertTrue(body.contains("海上日记"), "\(action) 开头：\(body.prefix(210))")
            XCTAssertTrue(body.contains("END"), "\(action) 结尾：\(body.suffix(165))")
            XCTAssertTrue(body.contains("/article")); XCTAssertFalse(body.contains("hiddenSecret"))
            XCTAssertFalse(body.contains("doEvil"))
            if action == .html {
                XCTAssertTrue(body.contains("hiddenStyle"))
                XCTAssertTrue(body.contains("<table>"))
                func embeddedCSS(in text: String) throws -> String {
                    let pattern = #"(?<=data:text/css;charset=utf-8;base64,)[A-Za-z0-9+/=]+"#
                    let range = try XCTUnwrap(text.range(of: pattern, options: .regularExpression))
                    let data = try XCTUnwrap(Data(base64Encoded: String(text[range])))
                    return String(decoding: data, as: UTF8.self)
                }
                let mainCSS = try embeddedCSS(in: body)
                XCTAssertTrue(mainCSS.contains("#3650a3"))
                XCTAssertTrue(try embeddedCSS(in: mainCSS).contains("data:image/png;base64,"))
                XCTAssertTrue(body.contains("data:text/css;charset=utf-8;base64,"))
                XCTAssertTrue(body.contains("data:image/png;base64,"))
                XCTAssertTrue(body.contains("Content-Security-Policy"))
                XCTAssertFalse(body.contains("src=\"" + base))
            } else { XCTAssertFalse(body.contains("hiddenStyle")) }
            if action == .md {
                XCTAssertTrue(body.contains("## 海上日记"))
                XCTAssertTrue(body.contains("| 城市 | 潮位 |\n| --- | --- |\n| 上海 | 高 \\| 低 |"))
                XCTAssertTrue(body.contains("```python\ndef tide():\n    return 3\n```"))
                XCTAssertTrue(body.contains("```html\n<section>\n  示例\n</section>\n```"))
                let image = try XCTUnwrap(body.range(of: #"(?<=!\[双色插图\]\(<)images-[^>]+\.png"#, options: .regularExpression))
                let bytes = try Data(contentsOf: folder.appendingPathComponent(String(body[image])))
                XCTAssertEqual(Array(bytes.prefix(8)), [137,80,78,71,13,10,26,10])
            }
            if action != .pdf { XCTAssertTrue(body.contains(base + "/more")) }
            let previous = try Data(contentsOf: file)
            let second = await run(["/plain"], action: action)
            XCTAssertFalse(second["/plain"]!.hasPrefix("已保存")); XCTAssertEqual(try Data(contentsOf: file), previous)
        }
    }
    func testMissingImageIsReportedWithoutLosingTheArticle() async throws {
        let result = await run(["/missing-picture"], action: .html)
        XCTAssertTrue(result["/missing-picture"]?.contains("1 项未能保存") == true)
        let saved = try String(contentsOf: folder.appendingPathComponent("1-同名_测试.html"), encoding: .utf8)
        XCTAssertTrue(saved.contains("missing"))
        XCTAssertFalse(saved.contains("src=\"/404"))
    }
    func testTimeoutAndCancellation() async {
        let timeout = await run(["/slow"])
        XCTAssertEqual(timeout["/slow"], "请求超时")
        let task = Task { await self.run((0..<24).map { "/concurrent/\($0)" }) }
        try? await Task.sleep(for: .milliseconds(70)); task.cancel()
        let rows = await task.value
        XCTAssertLessThan(rows.count, 24)
    }
}
#endif
