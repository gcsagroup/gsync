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

    // 状态码只能在协议范围内传给共享提示接口。声明长度只接受十进制数字，字段名不能藏入空白。
    func testResponseStatusAndFieldSyntax() throws {
        func response(_ start: String) throws -> StaticPageResponse {
            try StaticPageResponse(Data((start + "\r\n\r\n").utf8))
        }
        XCTAssertEqual(try response("HTTP/1.0 404 Missing").status, 404)
        XCTAssertEqual(try response("HTTP/1.1 200 OK\r\nContent-Length: 000").body, Data())
        for start in ["HTTP/1.1 2147483648", "HTTP/1.1 600", "HTTP/1.1 099", "HTTP/1.1 +200", "HTTP/1.x 200",
                      "HTTP/1.1 200 OK\r\nContent-Length: +0", "HTTP/1.1 200 OK\r\nContent-Length : 1",
                      "HTTP/1.1 200 OK\r\nContent-Encoding: gzip\r\ncontent-encoding: identity"] {
            XCTAssertThrowsError(try response(start), start)
        }
    }

    // 解析非零起始下标的响应切片。支持分块扩展和正常尾字段，只接受唯一完整的结束边界。
    func testChunkBoundariesAndTrailers() throws {
        func parse(_ chunks: String) throws -> Data {
            let wire = Data(("xHTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n" + chunks).utf8)
            return try StaticPageResponse(wire.dropFirst()).body
        }
        let text = "0123456789"
        let chunks = "a;tag=1\r\n\(text)\r\nA\r\n\(text)\r\n0\r\nX-Note: ok\r\n\r\n"
        XCTAssertEqual(try parse(chunks), Data((text + text).utf8))
        for invalid in ["+1\r\nx\r\n0\r\n\r\n", "0\r\n\r\nextra", "0\r\nBad\r\n\r\n",
                        "0\r\nContent-Length: 1\r\n\r\n", "0\r\nX-Note: ok\r\n", "0\r\n\r\nX: second\r\n\r\n"] {
            XCTAssertThrowsError(try parse(invalid), invalid)
        }
        // 不必先分配第二个大块即可拒绝声明总量超过 2 MiB 的响应。
        do {
            _ = try parse("1\r\nx\r\n200000\r\n")
            XCTFail("超过剩余正文额度仍在读取")
        } catch PBError.quota {}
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
