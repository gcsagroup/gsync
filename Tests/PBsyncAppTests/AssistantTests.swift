// 使用离线服务样本验证模型协议、搜索选择和收藏数据边界，不连接真实服务。
import XCTest
import PBsyncCore
@testable import PBsyncApp

final class AssistantTests: XCTestCase {
    /// 用户可以区分需要修改设置还是稍后重试，不需要识别服务状态码。
    func testServiceErrorsExplainNextSteps() {
        XCTAssertTrue(AssistantService.failureMessage(status: 401).contains("密钥"))
        XCTAssertTrue(AssistantService.failureMessage(status: 404).contains("地址"))
        XCTAssertTrue(AssistantService.failureMessage(status: 429).contains("额度"))
        XCTAssertTrue(AssistantService.failureMessage(status: 503).contains("稍后再试"))
        XCTAssertFalse(AssistantService.failureMessage(status: 418).contains("418"))
    }

    func testModelSearchPreservesIDAndRejectsPartialSearch() {
        let id = "gpt-4o-mini"
        let models = [id, "gpt-4o", "other"]
        let all = AssistantOptions(models, current: "custom:7b", query: "")
        XCTAssertEqual(all.rows, ["custom:7b"] + models)
        XCTAssertEqual(AssistantConfig.label(id), "GPT-4o Mini")
        let search = AssistantOptions(models, current: id, query: "GPT-4O M")
        XCTAssertEqual(search.rows, [id])
        XCTAssertEqual(search.choice(""), "")
        XCTAssertEqual(search.choice(id), id)
        XCTAssertEqual(AssistantOptions(models, current: id, query: "GPT-4o Mini").choice(""), id)
        XCTAssertEqual(AssistantOptions(models, current: id, query: " new:13b ").choice(""), "new:13b")
    }

    // 逐个检查默认地址、认证头和消息结构。切换地址必须丢弃旧凭据。
    func testProviders() throws {
        for provider in AssistantProvider.allCases {
            var config = AssistantConfig(provider: provider, address: provider.address, model: "test")
            XCTAssertEqual(config.canList, provider == .ollama)
            config.key = "local-test"
            XCTAssertTrue(config.canList)
            let list = try AssistantService.request(config, turns: nil)
            XCTAssertEqual(list.url?.lastPathComponent, provider == .ollama ? "tags" : "models")
            let request = try AssistantService.request(config, turns: [AssistantTurn(user: true, text: "问题")])
            XCTAssertFalse(try XCTUnwrap(request.url).absoluteString.contains(config.key))
            let body = try XCTUnwrap(JSONSerialization.jsonObject(with: XCTUnwrap(request.httpBody)) as? [String: Any])
            let header = provider == .gemini ? "x-goog-api-key" : provider == .claude ? "x-api-key" : "Authorization"
            XCTAssertEqual(request.value(forHTTPHeaderField: header), header == "Authorization" ? "Bearer local-test" : "local-test")
            if provider == .gemini {
                XCTAssertEqual(request.url?.lastPathComponent, "test:generateContent")
                XCTAssertNotNil(body["contents"])
            } else {
                XCTAssertEqual(body["model"] as? String, "test")
                XCTAssertNotNil(body["messages"])
            }
            if provider == .ollama { XCTAssertEqual(body["stream"] as? Bool, false) }
            if provider == .claude { XCTAssertEqual(body["max_tokens"] as? Int, 4096) }
            config.setAddress("https://example.org/v1")
            XCTAssertEqual(config.key, "")
            XCTAssertEqual(config.model, "")
            XCTAssertTrue(config.canList)
            for url in ["http://example.org", "https://user:pass@example.org", "https://example.org/?token=1"] {
                config.setAddress(url)
                XCTAssertThrowsError(try config.endpoint(list: false))
            }
        }
    }

    func testModelResponses() throws {
        let rows: [[String: Any]] = [
            ["name": "models/text", "supportedGenerationMethods": ["generateContent"]],
            ["name": "models/text"], ["name": "models/image", "supportedGenerationMethods": ["embedContent"]]
        ]
        XCTAssertEqual(try AssistantService.modelIDs(.gemini, from: ["models": rows]), ["text"])
        XCTAssertEqual(try AssistantService.modelIDs(.ollama, from: ["models": [["name": "a:7b"]]]), ["a:7b"])
        XCTAssertEqual(try AssistantService.modelIDs(.openAI, from: ["data": [["id": "z"], ["id": "a"]]]), ["a","z"])
        let parts: [[String: Any]] = [["thought": true, "text": "忽略"], ["text": "回答"]]
        XCTAssertEqual(try AssistantService.answer(.gemini, ["candidates": [["content": ["parts": parts]]]]), "回答")
        XCTAssertEqual(try AssistantService.answer(.claude, ["content": parts]), "回答")
        XCTAssertEqual(try AssistantService.answer(.ollama, ["message": ["content": "回答"]]), "回答")
        XCTAssertEqual(try AssistantService.answer(.grok, ["choices": [["message": ["content": "回答"]]]]), "回答")
        XCTAssertThrowsError(try AssistantService.answer(.openAI, [:]))
    }

    // 只有读完的正文可进请求，分类结果必须逐项对应，不能让模型移动未读收藏或构造路径。
    func testClassificationBoundary() throws {
        let source = #"""
        {"generation":7,"rows":[
        {"id":"destination","title":"技术","kind":"folder","url":"","parent":""},
        {"id":"first","title":"Swift\n笔记","kind":"bookmark","url":"https://example.org/secret","parent":""},
        {"id":"second","title":"未读","kind":"bookmark","url":"https://example.org/2","parent":""}]}
        """#
        let catalog = try JSONDecoder().decode(AssistantCatalog.self, from: Data(source.utf8))
        let items = catalog.articles
        let pages = [AssistantArticle(text: "正文"), AssistantArticle(reason: "不可读")]
        XCTAssertFalse(AssistantCatalog.requested("不要读取我的收藏"))
        XCTAssertTrue(AssistantCatalog.classification("帮我整理收藏夹，按主题分类。"))
        let text = try catalog.prompt("总结收藏", items: items, pages: pages)
        XCTAssertTrue(text.contains("Swift 笔记"))
        for field in ["技术", "未读", "first", "secret", "example.org"] { XCTAssertFalse(text.contains(field)) }
        XCTAssertTrue(try catalog.prompt("整理收藏", items: items, pages: pages).contains("技术"))
        let result = try catalog.suggestions(#"{"moves":[{"id":1,"folder":1}]}"#, items: items, pages: pages)
        XCTAssertEqual(result.first?.folder, "destination")
        for reply in [#"{"moves":[]}"#, #"{"moves":[{"id":2,"folder":1}]}"#,
                      #"{"moves":[{"id":1,"folder":0,"newFolder":"../bad"}]}"#,
                      #"{"moves":[{"id":1,"folder":1},{"id":1,"folder":0}]}"#,
                      #"{"moves":[{"id":1,"folder":2}]}"#] {
            XCTAssertThrowsError(try catalog.suggestions(reply, items: items, pages: pages))
        }
    }
}
