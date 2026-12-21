// 静态阅读的网络边界与分块完整性。所有样本均在内存中，不访问网络。
import XCTest
@testable import PBsyncCore

final class AssistantReaderTests: XCTestCase {
    func testPrivateAddressesAreRejected() {
        for ip in ["127.0.0.1", "10.0.0.1", "172.16.0.1", "192.168.1.1", "169.254.169.254", "100.64.0.1",
                   "::1", "::ffff:127.0.0.1", "fc00::1", "fe80::1", "2001:db8::1", "2002:7f00:1::"] {
            XCTAssertFalse(PublicPageConnection.isPublic(ip), ip)
        }
        XCTAssertTrue(PublicPageConnection.isPublic("8.8.8.8"))
        XCTAssertTrue(PublicPageConnection.isPublic("2606:4700:4700::1111"))
    }

    func testIncompleteDataCannotBecomeArticle() throws {
        func response(_ value: String) throws -> StaticPageResponse {
            try StaticPageResponse(Data(("HTTP/1.1 200 OK\r\n" + value).utf8))
        }
        let valid = try response("Transfer-Encoding: chunked\r\n\r\n3\r\nabc\r\n2\r\nde\r\n0\r\n\r\n")
        XCTAssertEqual(valid.body, Data("abcde".utf8))
        for input in ["Content-Length: 5\r\n\r\nabc", "Transfer-Encoding: chunked\r\n\r\n3\r\nabc\r\n",
                      "Transfer-Encoding: chunked\r\nContent-Length: 5\r\n\r\n0\r\n\r\n",
                      "Content-Length: 3\r\nContent-Length: 3\r\n\r\nabc", "Content-Encoding: gzip\r\n\r\nabc"] {
            XCTAssertThrowsError(try response(input))
        }
    }

    // 非 HTTPS 不进行解析。批量上限在排队前生效，同址的结果仍按原选择顺序逐条返回。
    func testReadingLimits() async throws {
        let reader = AssistantPageReader()
        let results = try await reader.read(["http://example.org", "http://example.org"])
        XCTAssertEqual(results.count, 2)
        XCTAssertTrue(results.allSatisfy { $0.text.isEmpty && !$0.reason.isEmpty })
        do {
            _ = try await reader.read(Array(repeating: "http://example.org", count: 13))
            XCTFail("超过上限应拒绝")
        } catch PBError.invalid(_) {}
    }
}
