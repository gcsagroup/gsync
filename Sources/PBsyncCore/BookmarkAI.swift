import Foundation
import BookmarkReader

public struct BookmarkAIService: Codable, Sendable {
    public var provider: BookmarkAIProvider = .custom
    public var endpoint = ""
    public var model = ""
    public var secret = ""
    public init() {}

    private enum CodingKeys: String, CodingKey { case provider, endpoint, model, secret }

    public init(from decoder: Decoder) throws {
        let fields = try decoder.container(keyedBy: CodingKeys.self)
        // 旧版仅提供兼容协议，保留其地址、模型和凭据。
        provider = try fields.decodeIfPresent(BookmarkAIProvider.self, forKey: .provider) ?? .custom
        endpoint = try fields.decode(String.self, forKey: .endpoint)
        model = try fields.decode(String.self, forKey: .model)
        secret = try fields.decodeIfPresent(String.self, forKey: .secret) ?? ""
    }

    fileprivate static func isLoopback(_ url: URL) -> Bool {
        ["localhost", "127.0.0.1", "[::1]", "::1"].contains(url.host?.lowercased() ?? "")
    }

    public func validatedEndpoint() throws -> URL {
        guard let url = URL(string: endpoint), webURL(url), url.fragment == nil,
              url.scheme?.lowercased() == "https" || Self.isLoopback(url) else {
            throw PBError.invalid("请输入完整的 HTTPS 模型接口。本机回环地址也支持 HTTP。")
        }
        return try provider.endpoint(url)
    }

    public func validatedURL() throws -> URL {
        let url = try validatedEndpoint()
        guard !model.trimmingCharacters(in: .whitespacesAndNewlines).isEmpty else { throw PBError.invalid("请先加载并选择模型，或手动填写模型名称。") }
        return url
    }
}

public struct AIClassification: Sendable {
    let urls: [String]
    public let summary: String
    public let points: [String]
    public let summaryQuotes: [String]
    public let pointQuotes: [[String]]
    public let folderId: String
    public let newFolder: String
    public let reason: String
}

public struct AIReportCitation: Hashable, Sendable {
    public let text: String
    public let source: String
    public let sourceNumber: Int
}

public struct AIReportLine: Sendable {
    public let topic: String?
    public let citations: [AIReportCitation]
    public var text: String { ([topic].compactMap { $0 } + citations.map(\.text)).joined(separator: "\n") }
    public var sources: [String] {
        var seen = Set<String>()
        return citations.map(\.source).filter { seen.insert($0).inserted }
    }
}

public struct AIFolderReport: Sendable {
    public let themes: [AIReportLine]
    public let differences: [AIReportLine]
}

public struct AIReportSource: Sendable {
    public let id: String
    public let summary: String
    public let points: [String]
    let summaryQuotes: [String]
    let quotes: [String]
    public init?(id: UUID, record: BookmarkAIRecord) {
        guard record.verified, let summary = record.summary, let points = record.points,
              let summaryQuotes = record.summaryQuotes, let pointQuotes = record.pointQuotes else { return nil }
        self.id = id.uuidString; self.summary = summary; self.points = points; self.summaryQuotes = summaryQuotes
        self.quotes = summaryQuotes + pointQuotes.flatMap { $0 }
    }
}

private struct AIPage: Decodable { let text: String; let next: String; let reason: String; let previous: Bool? }
private struct AIModelHTTPError: LocalizedError {
    let status: Int
    var errorDescription: String? { "模型接口返回 HTTP \(status)。" }
}
private final class AIRedirects: NSObject, URLSessionTaskDelegate {
    let origin: String?
    init(origin: String?) { self.origin = origin }
    func urlSession(_ session: URLSession, task: URLSessionTask, willPerformHTTPRedirection response: HTTPURLResponse,
                    newRequest request: URLRequest, completionHandler: @escaping (URLRequest?) -> Void) {
        guard let origin, let url = request.url, webURL(url), BookmarkAI.origin(url) == origin else { completionHandler(nil); return }
        completionHandler(request)
    }
}

public enum BookmarkAI {
    static func origin(_ url: URL) -> String? {
        guard webURL(url), let scheme = url.scheme?.lowercased(), let host = url.host?.lowercased() else { return nil }
        return "\(scheme)://\(host):\(url.port ?? (scheme == "https" ? 443 : 80))"
    }

    private static func session(origin: String?) -> URLSession {
        let config = URLSessionConfiguration.ephemeral
        config.httpShouldSetCookies = false
        config.httpCookieStorage = nil; config.urlCredentialStorage = nil; config.urlCache = nil
        // 本机模型可能需要数分钟生成一段回复。网页读取仍使用单独的较短超时。
        config.timeoutIntervalForRequest = origin == nil ? 300 : 120
        config.timeoutIntervalForResource = origin == nil ? 600 : 180
        return URLSession(configuration: config, delegate: AIRedirects(origin: origin), delegateQueue: nil)
    }

    private static func rawResponse(for request: URLRequest, session: URLSession, limit: Int, model: Bool) async throws -> (Data, HTTPURLResponse) {
        try Task.checkCancellation()
        let (stream, response) = try await session.bytes(for: request)
        guard let http = response as? HTTPURLResponse, http.statusCode == 200 else {
            let code = (response as? HTTPURLResponse)?.statusCode ?? 0
            if model { throw AIModelHTTPError(status: code) }
            throw PBError.invalid("网页返回 HTTP \(code)。")
        }
        guard http.expectedContentLength <= Int64(limit) else { throw PBError.invalid("响应过大，未能完整读取。") }
        var data = Data()
        for try await byte in stream {
            guard data.count < limit else { throw PBError.invalid("响应超过读取上限。") }
            data.append(byte)
            if data.count % 8192 == 0 { try Task.checkCancellation() }
        }
        try Task.checkCancellation()
        guard !data.isEmpty, http.value(forHTTPHeaderField: "Content-Range") == nil,
              http.value(forHTTPHeaderField: "Content-Encoding") != nil ||
              http.expectedContentLength < 0 || data.count == http.expectedContentLength else {
            throw PBError.invalid("服务器仅返回了部分内容。")
        }
        return (data, http)
    }

    /// 读完该收藏的每个网址和可识别的分页后，才把完整内容交给模型分段分析。
    static func read(_ addresses: [String]) async throws -> [String] {
        guard !addresses.isEmpty else { throw PBError.invalid("收藏没有可读取的网址。") }
        var chunks: [String] = [], totalBytes = 0
        for raw in addresses {
            guard let first = URL(string: raw), let origin = origin(first) else { throw PBError.invalid("收藏包含无法读取的网址。") }
            let client = session(origin: origin)
            defer { client.invalidateAndCancel() }
            var next: URL? = first
            var visited: Set<String> = []
            var count = 0
            while let url = next {
                try Task.checkCancellation()
                let key = url.absoluteString.components(separatedBy: "#")[0]
                guard count < 16, visited.insert(key).inserted, Self.origin(url) == origin else {
                    throw PBError.invalid("分页重复、跨站或超过 16 页。")
                }
                count += 1
                var request = URLRequest(url: url); request.timeoutInterval = 25
                let (data, response) = try await rawResponse(for: request, session: client, limit: 2 * 1024 * 1024, model: false)
                guard let final = response.url, Self.origin(final) == origin else { throw PBError.invalid("分页跳转到其他站点。") }
                let finalKey = final.absoluteString.components(separatedBy: "#")[0]
                if key != finalKey, !visited.insert(finalKey).inserted { throw PBError.invalid("分页跳转形成循环。") }
                let mime = response.mimeType?.lowercased()
                let html = ["text/html", "application/xhtml+xml"].contains(mime)
                guard html || mime == "text/plain" else { throw PBError.invalid("此网页格式暂不能确认全文。") }
                let text = try BookmarkWeb.decode(data, charset: response.textEncodingName)
                let page: AIPage = try decodeReader(text.utf8CString.withUnsafeBufferPointer {
                    pb_ai_page(final.absoluteString, $0.baseAddress, $0.count - 1, html ? 1 : 0)
                })
                if count == 1 && page.previous == true { throw PBError.invalid("收藏指向文章中间页，缺少前文。") }
                guard page.reason.isEmpty else { throw PBError.invalid(page.reason) }
                guard nonempty(page.text) else { throw PBError.invalid("未能识别正文。") }
                totalBytes += page.text.utf8.count
                guard totalBytes <= 32 * 1024 * 1024 else { throw PBError.invalid("收藏全文超过读取上限。") }
                let parts: [String] = try decodeReader(page.text.utf8CString.withUnsafeBufferPointer {
                    pb_ai_chunks($0.baseAddress, $0.count - 1)
                })
                guard !parts.isEmpty, parts.allSatisfy(nonempty) else { throw PBError.invalid("正文分段失败。") }
                chunks.append(contentsOf: parts)
                if page.next.isEmpty { next = nil }
                else {
                    guard let candidate = URL(string: page.next), Self.origin(candidate) == origin else { throw PBError.invalid("无法读取后续分页。") }
                    next = candidate
                }
            }
        }
        return chunks
    }

    private static func decodeReader<T: Decodable>(_ raw: UnsafeMutablePointer<CChar>?) throws -> T {
        guard let raw else { throw PBError.invalid("正文提取失败。") }
        defer { pb_free_page(raw) }
        return try JSONDecoder().decode(T.self, from: Data(bytes: raw, count: strlen(raw)))
    }

    private static func nonempty(_ text: String) -> Bool { !text.trimmingCharacters(in: .whitespacesAndNewlines).isEmpty }

    /// 从对话地址推导同一服务的模型列表，保留网关前缀和鉴权所需的查询参数。
    public static func availableModels(service: BookmarkAIService) async throws -> [String] {
        let listURL = try service.provider.listURL(from: service.validatedEndpoint())
        let client = session(origin: nil)
        defer { client.invalidateAndCancel() }
        var url = listURL
        var identifiers = Set<String>(), cursors = Set<String>()
        for _ in 0..<100 {
            var request = URLRequest(url: url)
            request.timeoutInterval = 20
            request.setValue("application/json", forHTTPHeaderField: "Accept")
            service.provider.authenticate(&request, secret: service.secret)
            let (data, _) = try await rawResponse(for: request, session: client, limit: 1024 * 1024, model: true)
            let page = try service.provider.modelPage(data)
            identifiers.formUnion(page.models)
            guard let next = page.next else { return identifiers.sorted() }
            // 分页游标只作为参数，永远不能改变请求的站点或路径。
            guard let value = next.value, value.utf8.count <= 8192, cursors.insert(value).inserted,
                  var parts = URLComponents(url: listURL, resolvingAgainstBaseURL: false) else { break }
            // 保留网关原始编码，避免游标内的加号被常见表单解析器解为一个空格。
            let safe = CharacterSet(charactersIn: "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-._~")
            guard let encoded = value.addingPercentEncoding(withAllowedCharacters: safe) else { break }
            var fields = (parts.percentEncodedQuery ?? "").split(separator: "&").map(String.init)
            fields.removeAll {
                $0.components(separatedBy: "=").first?.removingPercentEncoding == next.name
            }
            fields.append(next.name + "=" + encoded)
            parts.percentEncodedQuery = fields.joined(separator: "&")
            guard let nextURL = parts.url else { break }
            url = nextURL
        }
        throw PBError.invalid("模型列表分页重复或超出上限，未能完整加载。")
    }

    private static func ask<Input: Encodable, Reply: Decodable>(_ stage: Int32, _ input: Input, service: BookmarkAIService) async throws -> Reply {
        try Task.checkCancellation()
        let url = try service.provider.generationURL(from: service.validatedURL(), model: service.model)
        guard let prompt = pb_ai_prompt(stage) else { throw PBError.damaged }
        let system = String(cString: prompt), user = String(decoding: try Coding.encode(input), as: UTF8.self)
        var request = URLRequest(url: url)
        request.httpMethod = "POST"
        request.timeoutInterval = 300
        request.setValue("application/json", forHTTPHeaderField: "Content-Type")
        service.provider.authenticate(&request, secret: service.secret)
        let client = session(origin: nil)
        defer { client.invalidateAndCancel() }
        let formats: [BookmarkAIProvider.Format]
        let localChat = (service.provider == .custom || service.provider == .openai) && BookmarkAIService.isLoopback(url)
        if localChat {
            formats = [.schema, .object, .plain]
        } else {
            formats = [service.provider == .openai || service.provider == .grok ? .object : .plain]
        }
        for (index, format) in formats.enumerated() {
            var post = request
            post.httpBody = try service.provider.body(model: service.model, system: system, user: user, stage: stage, format: format, localChat: localChat)
            do {
                let (data, _) = try await rawResponse(for: post, session: client, limit: 1024 * 1024, model: true)
                return try service.provider.reply(Reply.self, data: data)
            } catch let error as AIModelHTTPError where index + 1 < formats.count && [400, 422].contains(error.status) {
                // 老版本本机服务可能仅支持 JSON 对象或普通对话。截断、无效结果和鉴权失败都不重试。
                continue
            }
        }
        throw PBError.damaged
    }

    private struct Segment: Encodable { let index: Int; let total: Int; let passages: [String] }
    private struct Selection: Decodable { let picks: [Int] }
    private struct Draft: Decodable { let text: String; let refs: [Int] }
    private struct ClassificationSelection: Decodable {
        let summary: Draft; let points: [Draft]; let folderId: String; let newFolder: String; let reason: Int
    }
    private struct Excerpt: Encodable { let id: String; let source: Int; let ref: Int; let text: String }
    private struct GroupSelection: Decodable { let themes: [Draft]; let differences: [Draft] }
    private struct Evidence: Encodable { let source: Int; let text: String }
    private struct Claim: Encodable {
        let index: Int
        let kind: String
        let text: String
        let evidence: [Evidence]
    }

    // 判定是否改写由语义复核完成。先去掉标点，拦下直接复制原文和仅返回关键词的情况。
    private static func prose(_ text: String, citing quotes: [String]) -> String? {
        func words(_ value: String) -> String {
            value.lowercased().filter { $0.isLetter || $0.isNumber }
        }
        let trimmed = text.trimmingCharacters(in: .whitespacesAndNewlines)
        let normalized = words(trimmed)
        let originals = quotes.map(words)
        guard normalized.count >= 4, !originals.contains(where: { $0.contains(normalized) }),
              pb_ai_strength_supported(trimmed, quotes.joined(separator: "\n")) != 0 else { return nil }
        let sentences = trimmed.components(separatedBy: CharacterSet(charactersIn: "。！？.!?；;，,：:\n")).map(words)
        let copiedCount = sentences.filter { sentence in
            sentence.count >= 8 && originals.contains { $0.contains(sentence) }
        }.reduce(0) { $0 + $1.count }
        return copiedCount * 2 < normalized.count ? trimmed : nil
    }

    private static func approved(_ text: String, kind: String, evidence: [Evidence], service: BookmarkAIService) async throws -> Bool {
        var checks = [Claim]()
        if kind == "共同点" || kind == "研究问题" {
            // 每篇独立支撑整句，单篇的地点、原因或范围不能借给别篇。
            for source in Set(evidence.map(\.source)).sorted() {
                checks.append(Claim(index: checks.count + 1, kind: kind == "研究问题" ? kind : "共同点（逐篇核对）", text: text,
                                    evidence: evidence.filter { $0.source == source }))
            }
        } else {
            checks = [Claim(index: 1, kind: kind, text: text, evidence: evidence)]
        }
        struct Review: Decodable { let approved: [Int] }
        let result: Review = try await ask(3, ["claims": checks], service: service)
        let accepted = Set(result.approved)
        guard accepted.count == result.approved.count, accepted.isSubset(of: checks.map(\.index)) else {
            throw PBError.invalid("模型核验返回了无效的结论编号。")
        }
        return accepted.count == checks.count
    }

    private static func grounded(_ draft: String, kind: String, evidence: [Evidence], service: BookmarkAIService) async throws -> String? {
        let quotes = evidence.map(\.text)
        if kind == "共同点" {
            struct Common: Decodable { let relation: String; let subject: String; let object: String }
            let common: Common = try await ask(5, ["evidence": evidence], service: service)
            if !common.subject.isEmpty || !common.object.isEmpty {
                let anchors = [common.subject, common.object].filter { !$0.isEmpty }
                let sources = Set(evidence.map(\.source))
                guard sources.allSatisfy({ source in
                    let original = evidence.filter { $0.source == source }.map(\.text)
                    return anchors.allSatisfy { anchor in original.contains { $0.range(of: anchor, options: .literal) != nil } }
                }), let raw = pb_ai_common_claim(common.relation, common.subject, common.object) else {
                    throw PBError.invalid("共同问题中有些用词无法在每篇原文中找到。")
                }
                defer { pb_free_page(raw) }
                let text = String(cString: raw)
                guard let check = pb_ai_common_check(common.relation, common.subject, common.object) else { throw PBError.damaged }
                defer { pb_free_page(check) }
                guard try await approved(String(cString: check), kind: "研究问题", evidence: evidence, service: service) else {
                    throw PBError.invalid("所引各篇无法分别支持这个共同问题。")
                }
                return text
            }
            guard common.relation == "none" else { throw PBError.invalid("模型未返回完整的共同问题。") }
        }
        if let text = prose(draft, citing: quotes), try await approved(text, kind: kind, evidence: evidence, service: service) {
            return text
        }
        let question: String
        switch kind {
        case "要点": return nil
        case "共同点": throw PBError.invalid("没有可以逐篇核对的共同问题。")
        case "差异": question = "差异：各篇在这一问题上分别得出了什么答案？按材料编号说明归属，保留各自条件。"
        default: question = "摘要：请换句式，从现象倒述解释。若原文给出了因果解释，可用“观察到的……，文章用……来解释。”。若原文作比较，可用“在……条件下，……比……更……”。照原文保持强度，原文没排序，不能使用“主要”“主导”“唯一”。实际写一句即可。"
        }
        struct Revision: Encodable { let question: String; let evidence: [Evidence] }
        struct Rewritten: Decodable { let text: String }
        let rewritten: Rewritten = try await ask(4, Revision(question: question, evidence: evidence), service: service)
        guard let text = prose(rewritten.text, citing: quotes), try await approved(text, kind: kind, evidence: evidence, service: service) else {
            throw PBError.invalid("重新归纳后，仍有结论无法由原文支持。")
        }
        return text
    }

    private static func selected<T>(_ refs: [Int], from entries: [T]) throws -> [T] {
        guard !refs.isEmpty, refs.allSatisfy({ $0 > 0 && $0 <= entries.count }) else {
            throw PBError.invalid("模型选择了不存在的正文编号，未能核对引用。")
        }
        var seen = Set<Int>()
        return refs.filter { seen.insert($0).inserted }.map { entries[$0 - 1] }
    }

    private static func shortPhrase(_ phrase: String, in passages: [String]) -> Bool {
        !phrase.isEmpty && phrase.utf8.count <= 64 && phrase == phrase.trimmingCharacters(in: .whitespacesAndNewlines) &&
        phrase.rangeOfCharacter(from: .controlCharacters) == nil &&
        passages.contains { $0.range(of: phrase, options: .literal) != nil }
    }

    public static func testConnection(service: BookmarkAIService) async throws {
        let sample = Segment(index: 1, total: 1, passages: ["本次观测记录了潮汐带来的盐度变化。"])
        let reply: Selection = try await ask(0, sample, service: service)
        _ = try selected(reply.picks, from: sample.passages)
    }

    public static func analyze(urls: [String], folders: [AIFolder], service: BookmarkAIService,
                               progress: @Sendable (Int, Int) async -> Void = { _, _ in }) async throws -> AIClassification {
        _ = try service.validatedURL()
        let chunks = try await read(urls)
        struct Synthesis: Encodable { let folders: [AIFolder]; let evidence: [String] }
        var evidence = [String](), seenPassages = Set<String>()
        for (index, text) in chunks.enumerated() {
            try Task.checkCancellation()
            await progress(index + 1, chunks.count)
            let passages = text.components(separatedBy: .newlines).filter(nonempty)
            guard !passages.isEmpty else { throw PBError.invalid("正文分段为空，不能核对全文。") }
            let selection: Selection = try await ask(0, Segment(index: index + 1, total: chunks.count, passages: passages), service: service)
            evidence += try selected(selection.picks.sorted(), from: passages).filter { seenPassages.insert($0).inserted }
        }
        let choice: ClassificationSelection = try await ask(1, Synthesis(folders: folders, evidence: evidence), service: service)
        let reason = try selected([choice.reason], from: evidence)[0]
        let folder = folders.first { $0.id == UUID(uuidString: choice.folderId) }
        guard choice.folderId.isEmpty ? shortPhrase(choice.newFolder, in: [reason]) : (choice.newFolder.isEmpty && folder != nil)
        else { throw PBError.invalid("模型未选择已有目录，或建议的新目录名称无法在分类依据的原文中核对。") }
        guard try await approved(folder?.name ?? choice.newFolder, kind: "分类",
                                 evidence: [Evidence(source: 1, text: reason)], service: service) else {
            throw PBError.invalid("所选目录无法由分类依据支持。")
        }
        func resolve(_ draft: Draft, kind: String) async throws -> (text: String, quotes: [String])? {
            let quotes = try selected(draft.refs, from: evidence)
            guard let text = try await grounded(draft.text, kind: kind, evidence: quotes.map { Evidence(source: 1, text: $0) },
                                                service: service) else { return nil }
            return (text, quotes)
        }
        guard let summary = try await resolve(choice.summary, kind: "摘要") else { throw PBError.damaged }
        var seen = Set([summary.text])
        var points = [(text: String, quotes: [String])]()
        for point in choice.points {
            if let verified = try await resolve(point, kind: "要点"), seen.insert(verified.text).inserted { points.append(verified) }
        }
        return AIClassification(urls: urls, summary: summary.text, points: points.map(\.text),
                                summaryQuotes: summary.quotes, pointQuotes: points.map(\.quotes), folderId: choice.folderId,
                                newFolder: choice.newFolder, reason: reason)
    }

    public static func summarize(_ items: [AIReportSource], service: BookmarkAIService) async throws -> AIFolderReport {
        let owners = Set(items.map(\.id))
        guard !items.isEmpty, owners.count == items.count else { throw PBError.invalid("请选择不重复且已核对原文的收藏。") }
        var excerpts = [Excerpt]()
        for (index, item) in items.enumerated() {
            var seen = Set<String>()
            for text in item.quotes where seen.insert(text).inserted {
                excerpts.append(Excerpt(id: String(index + 1), source: index + 1, ref: excerpts.count + 1, text: text))
            }
        }
        let grouped: GroupSelection = try await ask(2, ["items": excerpts], service: service)
        func lines(_ drafts: [Draft], difference: Bool) async throws -> [AIReportLine] {
            var result = [AIReportLine]()
            for draft in drafts {
                var quotes = try selected(draft.refs, from: excerpts)
                let sources = Set(quotes.map(\.source))
                if difference {
                    guard sources.count >= 2, Set(quotes.map(\.text)).count >= 2 else {
                        throw PBError.invalid("差异需要至少两篇不同收藏的原文支持。")
                    }
                } else if owners.count > 1 && sources.count < 2 {
                    continue
                }
                let kind = difference ? "差异" : (items.count > 1 ? "共同点" : "摘要")
                let mainConclusions = difference && drafts.count == 1 && items.count == 2 && sources.count == 2 &&
                    sources.allSatisfy { source in
                        let cited = Set(quotes.filter { $0.source == source }.map(\.text))
                        return cited.isSuperset(of: items[source - 1].summaryQuotes)
                    }
                let text: String
                if mainConclusions {
                    // 两篇主结论中的限定已经核过。对照时保留它们，并直接用各自的正文原句再审一次。
                    text = sources.sorted().map { "材料\($0)：" + items[$0 - 1].summary }.joined(separator: " ")
                    quotes = quotes.filter { items[$0.source - 1].summaryQuotes.contains($0.text) }
                    let proof = quotes.map { Evidence(source: $0.source, text: $0.text) }
                    guard try await approved(text, kind: kind, evidence: proof, service: service) else {
                        throw PBError.invalid("两篇主要结论的差异未能通过原文核验。")
                    }
                } else {
                    let proof = quotes.map { Evidence(source: $0.source, text: $0.text) }
                    guard let verified = try await grounded(draft.text, kind: kind, evidence: proof, service: service) else { throw PBError.damaged }
                    text = verified
                }
                result.append(AIReportLine(topic: text, citations: quotes.map {
                    AIReportCitation(text: $0.text, source: items[$0.source - 1].id, sourceNumber: $0.source)
                }))
            }
            return result
        }
        let themes = try await lines(grouped.themes, difference: false)
        var comparisons = [Draft](), singleSourceRefs = [Int]()
        for row in grouped.differences {
            let quotes = try selected(row.refs, from: excerpts)
            if Set(quotes.map(\.source)).count > 1 { comparisons.append(row) }
            else { singleSourceRefs.append(contentsOf: row.refs) }
        }
        if !singleSourceRefs.isEmpty {
            let quotes = try selected(singleSourceRefs, from: excerpts)
            if Set(quotes.map(\.source)).count > 1, Set(quotes.map(\.text)).count > 1 {
                // 模型有时把两篇的判断拆开写。从这些行绑定的原文重新写比较，不拼接草稿。
                comparisons.append(Draft(text: "", refs: singleSourceRefs))
            } else if comparisons.isEmpty {
                throw PBError.invalid("差异需要至少两篇不同收藏的原文支持。")
            }
        }
        let differences = try await lines(comparisons, difference: true)
        return AIFolderReport(themes: themes, differences: differences)
    }
}
