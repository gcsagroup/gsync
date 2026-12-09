import Foundation
import BookmarkReader

public enum BookmarkAIProvider: String, Codable, CaseIterable, Sendable {
    case custom, openai, claude, gemini, grok

    public var displayName: String {
        switch self {
        case .custom: "自定义 / 本机"
        case .openai: "OpenAI"
        case .claude: "Claude"
        case .gemini: "Gemini"
        case .grok: "Grok"
        }
    }

    public var defaultEndpoint: String {
        switch self {
        case .custom: ""
        case .openai: "https://api.openai.com/v1/chat/completions"
        case .claude: "https://api.anthropic.com/v1/messages"
        case .gemini: "https://generativelanguage.googleapis.com/v1beta/models"
        case .grok: "https://api.x.ai/v1/chat/completions"
        }
    }

    private var route: String {
        switch self {
        case .gemini: "/models"
        case .claude: "/messages"
        default: "/chat/completions"
        }
    }

    /// 只修改当前站点的路径。没有版本号的自定义完整地址仍可直接用于生成。
    func endpoint(_ url: URL) throws -> URL {
        guard var parts = URLComponents(url: url, resolvingAgainstBaseURL: false) else { throw Self.invalidURL }
        let original = parts.percentEncodedPath
        var path = original
        while path.hasSuffix("/") { path.removeLast() }
        let last = path.split(separator: "/").last
        if self == .gemini, path.hasSuffix(":generateContent"), let range = path.range(of: "/models/", options: .backwards) {
            path = String(path[..<range.lowerBound]) + route
        } else if path.hasSuffix(route) {
            // 已填写完整的生成接口，或 Gemini 的模型集合。
        } else if last == "v1" || last == "v1beta" || last == "v1alpha" {
            path += route
        } else if path.isEmpty || original.hasSuffix("/") || (self != .custom && self != .openai) {
            path += (self == .gemini ? "/v1beta" : "/v1") + route
        } else {
            return url
        }
        parts.percentEncodedPath = path
        guard let result = parts.url else { throw Self.invalidURL }
        return result
    }

    func listURL(from url: URL) throws -> URL {
        guard var parts = URLComponents(url: url, resolvingAgainstBaseURL: false),
              parts.percentEncodedPath.hasSuffix(route) else {
            throw PBError.invalid("无法从此地址确定模型列表接口。请填写带版本号的服务地址、标准生成地址，或手动填写模型名称。")
        }
        parts.percentEncodedPath = String(parts.percentEncodedPath.dropLast(route.count)) + "/models"
        guard let result = parts.url else { throw Self.invalidURL }
        return result
    }

    private static var invalidURL: PBError { .invalid("模型接口地址无效。") }

    private static func geminiID(_ name: String) -> String? {
        let id = name.hasPrefix("models/") ? String(name.dropFirst("models/".count)) : name
        let allowed = CharacterSet(charactersIn: "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_.")
        guard !id.isEmpty, id != ".", id != "..", id.unicodeScalars.allSatisfy(allowed.contains) else { return nil }
        return id
    }

    func generationURL(from url: URL, model: String) throws -> URL {
        guard self == .gemini else { return url }
        guard let id = Self.geminiID(model), var parts = URLComponents(url: url, resolvingAgainstBaseURL: false),
              parts.percentEncodedPath.hasSuffix("/models") else { throw PBError.invalid("Gemini 模型名称或接口地址无效。") }
        parts.percentEncodedPath += "/" + id + ":generateContent"
        guard let result = parts.url else { throw Self.invalidURL }
        return result
    }

    func authenticate(_ request: inout URLRequest, secret: String) {
        if self == .claude { request.setValue("2023-06-01", forHTTPHeaderField: "anthropic-version") }
        guard !secret.isEmpty else { return }
        switch self {
        case .claude: request.setValue(secret, forHTTPHeaderField: "x-api-key")
        case .gemini: request.setValue(secret, forHTTPHeaderField: "x-goog-api-key")
        default: request.setValue("Bearer " + secret, forHTTPHeaderField: "Authorization")
        }
    }

    enum Format { case plain, object, schema }

    func body(model: String, system: String, user: String, stage: Int32, format: Format, localChat: Bool) throws -> Data {
        var values: [String: Any]
        switch self {
        case .claude:
            values = ["model": model, "max_tokens": 4096, "system": system, "messages": [["role": "user", "content": user]]]
        case .gemini:
            values = ["systemInstruction": ["parts": [["text": system]]],
                      "contents": [["role": "user", "parts": [["text": user]]]],
                      "generationConfig": ["responseMimeType": "application/json"]]
        default:
            values = ["model": model, "stream": false, "messages": [["role": "system", "content": system], ["role": "user", "content": user]]]
            if format == .schema {
                guard let schema = pb_ai_response_format(stage) else { throw PBError.damaged }
                values["response_format"] = try JSONSerialization.jsonObject(with: Data(String(cString: schema).utf8))
            } else if format == .object {
                values["response_format"] = ["type": "json_object"]
            }
            if format != .plain && localChat { values["temperature"] = 0 }
        }
        return try JSONSerialization.data(withJSONObject: values)
    }

    private struct ModelPage: Decodable {
        struct Entry: Decodable { let id: String }
        let data: [Entry]
        let has_more: Bool?
        let last_id: String?
    }

    private struct GeminiPage: Decodable {
        struct Model: Decodable { let name: String; let supportedGenerationMethods: [String]? }
        let models: [Model]
        let nextPageToken: String?
    }

    func modelPage(_ data: Data) throws -> (models: [String], next: URLQueryItem?) {
        let failure = PBError.invalid("接口未返回可识别的模型列表。你仍可手动填写模型名称。")
        if self == .gemini {
            guard let page = try? JSONDecoder().decode(GeminiPage.self, from: data) else { throw failure }
            let ids = page.models.filter { $0.supportedGenerationMethods?.contains("generateContent") == true }
                .compactMap { Self.geminiID($0.name) }
            let next = page.nextPageToken.flatMap { $0.isEmpty ? nil : URLQueryItem(name: "pageToken", value: $0) }
            return (ids, next)
        }
        guard let page = try? JSONDecoder().decode(ModelPage.self, from: data) else { throw failure }
        let ids = page.data.map { $0.id.trimmingCharacters(in: .whitespacesAndNewlines) }.filter { !$0.isEmpty }
        if self == .claude {
            guard let more = page.has_more else { throw failure }
            if more {
                guard let cursor = page.last_id, !cursor.isEmpty else { throw failure }
                return (ids, URLQueryItem(name: "after_id", value: cursor))
            }
        }
        return (ids, nil)
    }

    private struct ChatReply: Decodable {
        struct Choice: Decodable {
            struct Message: Decodable { let content: String; let refusal: String? }
            let message: Message
            let finish_reason: String
        }
        let choices: [Choice]
    }

    private struct ClaudeReply: Decodable {
        struct Block: Decodable { let type: String; let text: String? }
        let stop_reason: String
        let content: [Block]
    }

    private struct GeminiReply: Decodable {
        struct Candidate: Decodable {
            struct Content: Decodable {
                struct Part: Decodable { let text: String?; let thought: Bool? }
                let parts: [Part]
            }
            let finishReason: String
            let content: Content
        }
        let candidates: [Candidate]
    }

    func reply<Output: Decodable>(_ type: Output.Type, data: Data) throws -> Output {
        let failure = PBError.invalid("模型未返回完整的结构化结果，请重试或检查模型设置。")
        let text: String
        switch self {
        case .claude:
            guard let reply = try? JSONDecoder().decode(ClaudeReply.self, from: data), reply.stop_reason == "end_turn",
                  reply.content.allSatisfy({ $0.type == "text" ? $0.text != nil : ["thinking", "redacted_thinking"].contains($0.type) })
            else { throw failure }
            text = reply.content.filter { $0.type == "text" }.compactMap(\.text).joined()
        case .gemini:
            guard let reply = try? JSONDecoder().decode(GeminiReply.self, from: data),
                  let first = reply.candidates.first, first.finishReason == "STOP",
                  first.content.parts.allSatisfy({ $0.thought == true || $0.text != nil }) else { throw failure }
            text = first.content.parts.filter { $0.thought != true }.compactMap(\.text).joined()
        default:
            guard let reply = try? JSONDecoder().decode(ChatReply.self, from: data),
                  let first = reply.choices.first, first.finish_reason == "stop",
                  first.message.refusal?.isEmpty != false else { throw failure }
            text = first.message.content
        }
        guard let result = try? JSONDecoder().decode(type, from: Data(text.utf8)) else { throw failure }
        return result
    }
}
