// 只读取用户确认的公开静态网页。逐跳核验地址并直连已验证 IP，TLS 仍按原域名校验证书。
import Foundation
import Network
import Security
import BookmarkReader

/// 失败记录只包含本地原因，不将网络异常、原始 URL 或响应头交给模型。
public struct AssistantArticle: Equatable, Sendable {
    public let text: String
    public let reason: String
    public init(text: String = "", reason: String = "") { self.text = text; self.reason = reason }
}

/// 同一次解锁内按 URL 复用成功正文，最多并行四篇。锁定后释放整个读取器。
public actor AssistantPageReader {
    private var cache = [String: AssistantArticle]()
    private var order = [String]()
    public init() {}

    /// 同批重复地址只请求一次，返回顺序严格对应传入的收藏。
    public func read(_ urls: [String]) async throws -> [AssistantArticle] {
        guard (1...12).contains(urls.count) else { throw PBError.invalid("请选择 1 至 12 篇收藏。") }
        var results = [String: AssistantArticle]()
        var seen = Set<String>()
        let pending = urls.filter { seen.insert($0).inserted && cache[$0] == nil }
        for url in urls { results[url] = cache[url] }
        try await withThrowingTaskGroup(of: (String, AssistantArticle).self) { group in
            var index = 0
            func next() {
                guard index < pending.count else { return }
                let url = pending[index]
                index += 1
                group.addTask { (url, await Self.fetch(url)) }
            }
            for _ in 0..<4 { next() }
            while let (url, article) = try await group.next() {
                try Task.checkCancellation()
                results[url] = article
                if !article.text.isEmpty {
                    cache[url] = article
                    order.removeAll { $0 == url }
                    order.append(url)
                    if order.count > 48 { cache.removeValue(forKey: order.removeFirst()) }
                }
                next()
            }
        }
        try Task.checkCancellation()
        return urls.map { results[$0] ?? AssistantArticle(reason: "读取失败") }
    }

    private static func fetch(_ address: String) async -> AssistantArticle {
        var target = URL(string: address)
        let deadline = DispatchTime.now() + .seconds(15)
        do {
            for _ in 0...5 {
                try Task.checkCancellation()
                guard let url = target, url.scheme?.lowercased() == "https", url.user == nil, url.password == nil,
                      let host = url.host(percentEncoded: true), !host.isEmpty else {
                    return AssistantArticle(reason: "只能阅读以 https:// 开头的公开网页")
                }
                let name = host.trimmingCharacters(in: CharacterSet(charactersIn: "[]"))
                let addresses = try await PublicPageConnection.resolve(name)
                let response = try await PublicPageConnection().get(url, name: name, addresses: addresses, deadline: deadline)
                if [301,302,303,307,308].contains(response.status), let location = response.headers["location"] {
                    target = URL(string: location, relativeTo: url)?.absoluteURL
                    continue
                }
                guard response.status == 200 else {
                    let reason = (200..<300).contains(response.status) ? "没有找到正文" : webpageStatus(response.status)
                    return AssistantArticle(reason: reason)
                }
                return try extract(url, response)
            }
        } catch { return AssistantArticle(reason: "未能读取网页，请稍后再试") }
        return AssistantArticle(reason: "网页跳转次数过多")
    }

    /// 复用 Android 和桌面相同的静态正文检查，不加载脚本、图片或外链资源。
    static func extract(_ url: URL, _ response: StaticPageResponse) throws -> AssistantArticle {
        let info = HTTPURLResponse(url: url, statusCode: 200, httpVersion: nil, headerFields: response.headers)
        let html = ["text/html", "application/xhtml+xml"].contains(info?.mimeType ?? "")
        guard html || info?.mimeType == "text/plain" else { return AssistantArticle(reason: "网页没有可读的文字") }
        let source = try BookmarkWeb.decode(response.body, charset: info?.textEncodingName)
        let result = source.utf8CString.withUnsafeBufferPointer {
            pb_ai_page(url.absoluteString, $0.baseAddress, $0.count - 1, html ? 1 : 0)
        }
        guard let result else { throw PBError.damaged }
        defer { pb_free_page(result) }
        struct Page: Decodable { let text, next, reason: String; let previous: Bool }
        let page = try JSONDecoder().decode(Page.self, from: Data(bytes: result, count: strlen(result)))
        if page.previous || !page.next.isEmpty { return AssistantArticle(reason: "未能读完所有页面") }
        if page.text.utf16.count > 24_000 { return AssistantArticle(reason: "文章太长，无法读完") }
        return AssistantArticle(text: page.text, reason: page.reason)
    }
}
