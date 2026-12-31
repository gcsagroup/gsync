// 用并发安全的内存读取记录核对请求去重、输出顺序和会话内缓存，不建立网络连接。
import Foundation
import XCTest
@testable import PBsyncCore

private actor PageRequests {
    private(set) var count = 0

    func read(_ address: String) -> AssistantArticle {
        count += 1
        if address.hasSuffix("/fail") { return AssistantArticle(reason: "未能读取网页") }
        return AssistantArticle(text: Data(address.utf8).base64EncodedString())
    }
}

final class AssistantPageCacheTests: XCTestCase {
    // 真实片段不参与请求，转义井号、不同查询及两种 Unicode 编码必须保持独立。
    func testAddressIdentityAndOrder() async throws {
        let requests = PageRequests()
        let reader = AssistantPageReader { await requests.read($0) }
        let root = "https://example.org/"
        let paths = ["a#one", "a?q=1", "a#two", "a%23one", "\u{e9}", "e\u{301}"]
        let articles = try await reader.read(paths.map { root + $0 })
        let expected = ["a", "a?q=1", "a", "a%23one", "\u{e9}", "e\u{301}"]
        XCTAssertEqual(articles.map(\.text), expected.map { Data((root + $0).utf8).base64EncodedString() })
        _ = try await reader.read([root + "a#three"])
        let count = await requests.count
        XCTAssertEqual(count, 5)
    }

    // 先填满 48 个地址，再命中最早条目。新增页面应淘汰第二个条目，失败响应允许重试。
    func testRecencyAndFailures() async throws {
        let requests = PageRequests()
        let reader = AssistantPageReader { await requests.read($0) }
        let root = "https://example.org/"
        for index in 0..<48 {
            _ = try await reader.read([root + String(index)])
        }
        for path in ["0", "48", "0"] {
            _ = try await reader.read([root + path])
        }
        let afterHit = await requests.count
        XCTAssertEqual(afterHit, 49)
        _ = try await reader.read([root + "1"])
        let afterMiss = await requests.count
        XCTAssertEqual(afterMiss, 50)
        for _ in 0..<2 {
            let failure = try await reader.read([root + "fail"])
            XCTAssertEqual(failure.first?.reason, "未能读取网页")
        }
        let afterFailure = await requests.count
        XCTAssertEqual(afterFailure, 52)
    }

    // 排队前已取消的阅读任务不能发起第一批下载，也不能把取消当成一般读取失败。
    func testCancelledBatchSkipsRequests() async throws {
        let requests = PageRequests()
        let reader = AssistantPageReader { await requests.read($0) }
        let task = Task {
            withUnsafeCurrentTask { $0?.cancel() }
            return try await reader.read(["https://example.org/page"])
        }
        do {
            _ = try await task.value
            XCTFail("已取消的任务仍返回正文")
        } catch is CancellationError {}
        let count = await requests.count
        XCTAssertEqual(count, 0)
    }
}
