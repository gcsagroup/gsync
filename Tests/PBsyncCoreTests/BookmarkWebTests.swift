#if os(macOS)
import XCTest
import PDFKit
@testable import PBsyncCore

private actor PageResults {
    var rows: [String: String] = [:]
    func record(_ row: WebBookmark, _ status: String) { rows[row.id] = status }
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
        XCTAssertEqual(results["/head"], "可访问 · HTTP 200")
        XCTAssertEqual(results["/redirect"], "可访问 · HTTP 200")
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
            XCTAssertEqual(result["/empty"], "没有可保存的静态正文")
            XCTAssertEqual(result["/oversize"], "网页超过 2 MB")
            XCTAssertTrue(result["/binary"]?.contains("类型") == true)
            let file = folder.appendingPathComponent("1-同名_测试." + action.rawValue)
            var body: String
            if action == .pdf {
                let pdf = try XCTUnwrap(PDFDocument(url: file))
                XCTAssertGreaterThan(pdf.pageCount, 1)
                body = try XCTUnwrap(pdf.string)
            } else { body = try String(contentsOf: file, encoding: .utf8) }
            XCTAssertTrue(body.contains("海上日记")); XCTAssertTrue(body.contains("END"))
            XCTAssertTrue(body.contains("/article")); XCTAssertFalse(body.contains("hiddenSecret"))
            XCTAssertFalse(body.contains("hiddenStyle")); XCTAssertFalse(body.contains("doEvil"))
            if action != .pdf { XCTAssertTrue(body.contains(base + "/more")) }
            let previous = try Data(contentsOf: file)
            let second = await run(["/plain"], action: action)
            XCTAssertFalse(second["/plain"]!.hasPrefix("已保存")); XCTAssertEqual(try Data(contentsOf: file), previous)
        }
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
