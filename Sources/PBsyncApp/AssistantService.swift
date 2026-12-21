// 手机助手的模型协议与短期请求。配置仅由主应用读取，不交给凭据扩展或写入保险库。
import Foundation
import PBsyncCore

enum AssistantProvider: String, CaseIterable, Codable, Sendable {
    case openAI = "OpenAI", claude = "Claude", gemini = "Gemini", grok = "Grok", ollama = "Ollama"

    var address: String {
        switch self {
        case .openAI: return "https://api.openai.com/v1/chat/completions"
        case .claude: return "https://api.anthropic.com/v1/messages"
        case .gemini: return "https://generativelanguage.googleapis.com/v1beta/models"
        case .grok: return "https://api.x.ai/v1/chat/completions"
        case .ollama: return "https://ollama.com/api"
        }
    }
}

struct AssistantConfig: Codable, Equatable, Sendable {
    var provider = AssistantProvider.openAI
    var address = AssistantProvider.openAI.address
    var key = ""
    var model = ""

    /// 名称只用于展示。搜索、选中与请求使用原始 ID，包括 Ollama 的标签。
    static func label(_ id: String) -> String {
        var text = ""
        for word in id.split(whereSeparator: { $0 == "-" || $0 == "_" }) {
            if !text.isEmpty { text += word.first?.isNumber == true ? "-" : " " }
            if ["gpt", "api"].contains(word.lowercased()) { text += word.uppercased() }
            else { text += word.prefix(1).uppercased() + String(word.dropFirst()) }
        }
        return text.isEmpty ? id : text
    }

    /// 服务地址变更时同时丢弃凭据与模型，防止把旧密钥发送给新主机。
    mutating func setAddress(_ value: String) {
        guard address != value else { return }
        address = value; model = ""; key = ""
    }

    var canList: Bool {
        guard let url = try? endpoint(list: true) else { return false }
        return !key.isEmpty || provider == .ollama || url.host?.lowercased() != URL(string: provider.address)?.host?.lowercased()
    }

    func endpoint(list: Bool) throws -> URL {
        let invalid = PBError.invalid("请检查服务地址和服务密钥。")
        guard var parts = URLComponents(string: address), let host = parts.host, !host.isEmpty,
              parts.user == nil, parts.password == nil, parts.query == nil, parts.fragment == nil,
              !key.contains(where: { $0.isNewline }) else { throw invalid }
        var secure = parts.scheme?.lowercased() == "https"
        #if DEBUG
        if parts.scheme == "http" && ["localhost","127.0.0.1","[::1]","::1"].contains(host) { secure = true }
        #endif
        guard secure else { throw PBError.invalid("服务地址请以 https:// 开头。") }
        var path = parts.percentEncodedPath
        while path.hasSuffix("/") { path.removeLast() }
        switch provider {
        case .gemini:
            if path.isEmpty { path = "/v1beta" }
            if let range = path.range(of: "/models/") { path = String(path[..<range.lowerBound]) }
            if !path.hasSuffix("/models") { path += "/models" }
            if !list {
                let id = model.hasPrefix("models/") ? String(model.dropFirst(7)) : model
                guard !id.isEmpty, let escaped = id.addingPercentEncoding(withAllowedCharacters: .alphanumerics) else { throw invalid }
                path += "/" + escaped + ":generateContent"
            }
        case .ollama:
            if path.hasSuffix("/api/tags") || path.hasSuffix("/api/chat") { path.removeLast(5) }
            if !path.hasSuffix("/api") { path += "/api" }
            path += list ? "/tags" : "/chat"
        default:
            let suffix = provider == .claude ? "/messages" : "/chat/completions"
            if path.isEmpty { path = "/v1" }
            if ["/v1","/v1alpha","/v1beta"].contains(where: { path.hasSuffix($0) }) { path += suffix }
            if list {
                if path.hasSuffix(suffix) { path.removeLast(suffix.count) }
                else if let slash = path.lastIndex(of: "/") { path = String(path[..<slash]) }
                path += "/models"
            }
        }
        parts.percentEncodedPath = path
        guard let url = parts.url else { throw invalid }
        return url
    }
}

/// 选择页和设置表单使用相同的筛选规则。搜索词只有精确匹配或没有候选时才可以直接提交。
struct AssistantOptions {
    let rows: [String]
    let typed: String

    init(_ models: [String], current: String, query: String) {
        let value = query.trimmingCharacters(in: .whitespacesAndNewlines)
        typed = value
        let all = (current.isEmpty ? [] : [current]) + models.filter { $0 != current }
        rows = all.filter {
            value.isEmpty || $0.localizedCaseInsensitiveContains(value) ||
                AssistantConfig.label($0).localizedCaseInsensitiveContains(value)
        }
    }

    func choice(_ selected: String) -> String {
        if !selected.isEmpty && rows.contains(selected) { return selected }
        if rows.isEmpty || rows.contains(typed) { return typed }
        if rows.count == 1 && AssistantConfig.label(rows[0]).caseInsensitiveCompare(typed) == .orderedSame {
            return rows[0]
        }
        return ""
    }
}

struct AssistantTurn: Sendable {
    let user: Bool
    let text: String
}

/// 不允许重定向、Cookie、系统保存的登录态和磁盘缓存。每次调用独占一个可取消的短期会话。
private final class AssistantRedirects: NSObject, URLSessionTaskDelegate {
    func urlSession(_ session: URLSession, task: URLSessionTask, willPerformHTTPRedirection response: HTTPURLResponse,
                    newRequest request: URLRequest, completionHandler: @escaping (URLRequest?) -> Void) {
        completionHandler(nil)
    }
}

enum AssistantService {
    typealias Object = [String: Any]

    static func request(_ config: AssistantConfig, turns: [AssistantTurn]?) throws -> URLRequest {
        var request = URLRequest(url: try config.endpoint(list: turns == nil))
        let provider = config.provider
        if provider == .claude { request.setValue("2023-06-01", forHTTPHeaderField: "anthropic-version") }
        if !config.key.isEmpty {
            switch provider {
            case .gemini: request.setValue(config.key, forHTTPHeaderField: "x-goog-api-key")
            case .claude: request.setValue(config.key, forHTTPHeaderField: "x-api-key")
            default: request.setValue("Bearer " + config.key, forHTTPHeaderField: "Authorization")
            }
        }
        guard let turns else { return request }
        let rows: [Object] = turns.map { turn in
            if provider == .gemini { return ["role": turn.user ? "user" : "model", "parts": [["text": turn.text]]] }
            return ["role": turn.user ? "user" : "assistant", "content": turn.text]
        }
        var body: Object = provider == .gemini ? ["contents": rows] : ["model": config.model, "messages": rows]
        if provider == .claude { body["max_tokens"] = 4096 }
        if provider == .ollama { body["stream"] = false }
        request.httpMethod = "POST"
        request.setValue("application/json", forHTTPHeaderField: "Content-Type")
        request.httpBody = try JSONSerialization.data(withJSONObject: body)
        return request
    }

    /// 仅使用状态码给出可操作的建议，服务返回的正文可能包含请求地址和密钥。
    static func failureMessage(status: Int) -> String {
        switch status {
        case 401, 403: return "无法使用这个模型，请检查服务密钥和使用权限。"
        case 404: return "找不到服务或模型，请检查服务地址和模型名称。"
        case 429: return "请求过多或额度不足，请稍后再试或检查剩余额度。"
        case 500...: return "模型服务暂时不可用，请稍后再试。"
        default: return "请求未完成，请检查模型设置。"
        }
    }

    private static func send(_ request: URLRequest) async throws -> Object {
        try Task.checkCancellation()
        let options = URLSessionConfiguration.ephemeral
        options.urlCache = nil; options.httpCookieStorage = nil; options.urlCredentialStorage = nil
        options.timeoutIntervalForRequest = request.httpBody == nil ? 20 : 90
        options.timeoutIntervalForResource = request.httpBody == nil ? 20 : 100
        let session = URLSession(configuration: options, delegate: AssistantRedirects(), delegateQueue: nil)
        defer { session.invalidateAndCancel() }
        let (bytes, response) = try await session.bytes(for: request)
        guard let http = response as? HTTPURLResponse else { throw PBError.unavailable }
        guard (200...299).contains(http.statusCode) else {
            throw PBError.invalid(failureMessage(status: http.statusCode))
        }
        var data = Data()
        for try await byte in bytes {
            guard data.count < 2_097_152 else { throw PBError.damaged }
            data.append(byte)
        }
        try Task.checkCancellation()
        guard let object = try JSONSerialization.jsonObject(with: data) as? Object else { throw PBError.damaged }
        return object
    }

    static func models(_ config: AssistantConfig) async throws -> [String] {
        guard config.canList else { return [] }
        let response = try await send(request(config, turns: nil))
        return try modelIDs(config.provider, from: response)
    }

    static func modelIDs(_ provider: AssistantProvider, from response: Object) throws -> [String] {
        let named = provider == .gemini || provider == .ollama
        guard let list = response[named ? "models" : "data"] as? [Object] else { throw PBError.damaged }
        var names = Set<String>()
        for row in list {
            guard var name = row[named ? "name" : "id"] as? String else { continue }
            if provider == .gemini {
                if let methods = row["supportedGenerationMethods"] as? [String], !methods.contains("generateContent") { continue }
                if name.hasPrefix("models/") { name.removeFirst(7) }
            }
            if !name.trimmingCharacters(in: .whitespacesAndNewlines).isEmpty && name.utf16.count <= 256 { names.insert(name) }
        }
        return names.sorted()
    }

    static func chat(_ config: AssistantConfig, _ turns: [AssistantTurn]) async throws -> String {
        let response = try await send(request(config, turns: turns))
        return try answer(config.provider, response)
    }

    static func answer(_ provider: AssistantProvider, _ response: Object) throws -> String {
        func text(_ parts: Any?) -> String {
            (parts as? [Object] ?? []).compactMap { $0["thought"] as? Bool == true ? nil : $0["text"] as? String }.joined()
        }
        let result: String?
        switch provider {
        case .gemini:
            let candidate = (response["candidates"] as? [Object])?.first
            result = text((candidate?["content"] as? Object)?["parts"])
        case .claude: result = text(response["content"])
        case .ollama: result = (response["message"] as? Object)?["content"] as? String
        default:
            let choice = (response["choices"] as? [Object])?.first
            result = (choice?["message"] as? Object)?["content"] as? String
        }
        guard let reply = result?.trimmingCharacters(in: .whitespacesAndNewlines),
              !reply.isEmpty, reply.utf16.count <= 64_000 else { throw PBError.invalid("模型未返回有效答复。") }
        return reply
    }
}
