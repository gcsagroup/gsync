import BookmarkReader
import XCTest

final class BookmarkAIReaderTests: XCTestCase {
    private struct Page: Decodable {
        let text: String
        let next: String
        let reason: String
        let previous: Bool
    }

    private func parse(_ source: String) throws -> Page {
        let result = source.utf8CString.withUnsafeBufferPointer {
            pb_ai_page("https://example.test/a", $0.baseAddress, $0.count - 1, 1)
        }
        let pointer = try XCTUnwrap(result)
        defer { pb_free_page(pointer) }
        return try JSONDecoder().decode(Page.self, from: Data(bytes: pointer, count: strlen(pointer)))
    }

    func testOnlyCompletePageProducesEvidence() throws {
        for input in [
            "<h1>一份具有误导性的长标题</h1>",
            "<article class='article-intro'>这里只提供一段可以误导分类的导语。</article>",
            "<main><div>Loading article content, please wait.</div></main>",
            "<main aria-busy='true'><p>这段导语加载好了，正文仍在加载。</p></main>",
            "<article><p>一份只有当前页的文档。</p><footer>Page 1 of 2</footer></article>",
            "<article><p>不能根据此段预览分类。</p><button>展开全文</button></article>",
            "<article><p>无法确认异站后续页面。</p><a rel='next' href='https://other.test/p2'>下一页</a></article>"
        ] {
            let page = try parse(input)
            XCTAssertFalse(page.reason.isEmpty, input)
            XCTAssertEqual(page.text, "", input)
            XCTAssertEqual(page.next, "", input)
        }
        let page = try parse("<main><h1>标题</h1><p class='article-intro'>导语。</p><p>这里是结论所在的最后一段。</p></main><a rel='next' href='/b'>下一页</a>")
        XCTAssertTrue(page.reason.isEmpty)
        XCTAssertTrue(page.text.contains("最后一段"))
        XCTAssertEqual(page.next, "https://example.test/b")
        let later = try parse("<link rel='prev' href='/a'><article><p>从第二页直接开始会缺少前文。</p></article>")
        XCTAssertTrue(later.previous)
    }

    func testChunkingRetainsEveryByteAcrossChineseEmojiAndLongParagraphs() throws {
        let long = String(repeating: "𠮷", count: 3100) + "但是这项结论仅限本观测期。"
        let source = String(repeating: "观测𠮷 🌊\r\n", count: 999) + long
        let pointer = try XCTUnwrap(source.utf8CString.withUnsafeBufferPointer {
            pb_ai_chunks($0.baseAddress, $0.count - 1)
        })
        defer { pb_free_page(pointer) }
        let parts = try JSONDecoder().decode([String].self, from: Data(bytes: pointer, count: strlen(pointer)))
        XCTAssertGreaterThan(parts.count, 3)
        XCTAssertEqual(Array(parts.joined().utf8), Array(source.utf8))
        XCTAssertEqual(parts.last, long, "长段的限定条件必须与正文同属一个可引用段落")
        XCTAssertTrue(parts.dropLast().allSatisfy { $0.utf8.count <= 6000 && $0.hasSuffix("\r\n") })
    }

    func testTitlesSidebarAndPaginationAreNotEvidenceAndOutsideGateStillBlocks() throws {
        let document = "<h1>度假指南</h1><div>广告宣称位于河口。</div><main role='main'><h1>去近岸旅行</h1><p>两站的观测只涉及盐度和降雨。</p><a rel='next' href='/tail'>下一页</a></main>"
        let page = try parse(document)
        XCTAssertEqual(page.text, "两站的观测只涉及盐度和降雨。")
        XCTAssertEqual(page.next, "https://example.test/tail")
        let blocked = try parse(document + "<div>请登录后查看全文</div>")
        XCTAssertFalse(blocked.reason.isEmpty)
        XCTAssertTrue(blocked.text.isEmpty)
        for footer in ["<p>更正：末次观测推翻了前段所说的趋势。</p>", "<div>正文尚未完成，正在加载正文。</div>"] {
            let ambiguous = try parse(document + footer)
            XCTAssertFalse(ambiguous.reason.isEmpty)
            XCTAssertTrue(ambiguous.text.isEmpty)
        }
    }
}
