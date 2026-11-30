import Foundation
import WebKit
import BookmarkReader

public enum WebAction: String, CaseIterable, Sendable {
    case check, md, pdf, html
    public var label: String {
        switch self {
        case .check: return "检测有效性"
        case .md: return "Markdown"
        case .pdf: return "PDF"
        case .html: return "HTML"
        }
    }
}

public struct WebBookmark: Identifiable, Hashable, Sendable {
    public let id: String
    public let title: String
    public let address: String

    public init(id: String, title: String, address: String) {
        self.id = id; self.title = title; self.address = address
    }
    public static func list(_ items: [Item]) -> [Self] {
        items.filter { $0.kind == .bookmark }.flatMap { item in
            item.urls.enumerated().map { index, url in
                Self(id: "\(item.id)-\(index)", title: item.title, address: url)
            }
        }.sorted { ($0.title, $0.id) < ($1.title, $1.id) }
    }
}

private func webURL(_ url: URL?) -> Bool {
    guard let url, let scheme = url.scheme?.lowercased(), ["http", "https"].contains(scheme),
          url.host?.isEmpty == false, url.user == nil, url.password == nil else { return false }
    return true
}

private final class PageRedirects: NSObject, URLSessionTaskDelegate {
    let document: String?
    init(document: String? = nil) { self.document = document }
    func urlSession(_ session: URLSession, task: URLSessionTask, willPerformHTTPRedirection response: HTTPURLResponse,
                    newRequest request: URLRequest, completionHandler: @escaping (URLRequest?) -> Void) {
        let downgrade = response.url?.scheme?.lowercased() == "https" && request.url?.scheme?.lowercased() == "http"
        let allowed = document.map { pb_archive_accepts_url($0, request.url?.absoluteString ?? "") != 0 } ?? true
        completionHandler(webURL(request.url) && !downgrade && allowed ? request : nil)
    }
}

public enum BookmarkWeb {
    public static let concurrency = 4
    private static let byteLimit = 2 * 1024 * 1024

    public static func run(_ bookmarks: [WebBookmark], action: WebAction, directory: URL?,
                           update: @escaping @Sendable (WebBookmark, String) async -> Void) async {
        await withTaskGroup(of: (WebBookmark, String).self) { group in
            var next = bookmarks.enumerated().makeIterator()
            func enqueue() {
                guard !Task.isCancelled, let (index, item) = next.next() else { return }
                group.addTask {
                    do {
                        let message = try await process(item, index: index, action: action, directory: directory)
                        return (item, message)
                    } catch let error as URLError {
                        switch error.code {
                        case .timedOut: return (item, "请求超时")
                        case .appTransportSecurityRequiresSecureConnection: return (item, "系统限制明文 HTTP")
                        case .cancelled: return (item, "已取消")
                        default: return (item, "无法连接 · \(error.localizedDescription)")
                        }
                    } catch { return (item, error.localizedDescription) }
                }
            }
            for _ in 0..<concurrency { enqueue() }
            for await (item, status) in group {
                if Task.isCancelled { group.cancelAll(); break }
                await update(item, status)
                enqueue()
            }
        }
    }

    private static func process(_ item: WebBookmark, index: Int, action: WebAction, directory: URL?) async throws -> String {
        guard let original = URL(string: item.address), webURL(original) else {
            throw PBError.invalid("不支持此网址")
        }
        let config = URLSessionConfiguration.ephemeral
        config.httpCookieStorage = nil; config.urlCredentialStorage = nil; config.urlCache = nil
        config.httpShouldSetCookies = false
        config.timeoutIntervalForRequest = 10; config.timeoutIntervalForResource = 15
        let session = URLSession(configuration: config, delegate: PageRedirects(), delegateQueue: nil)
        defer { session.invalidateAndCancel() }
        func fetch(_ method: String) async throws -> (URLSession.AsyncBytes, HTTPURLResponse) {
            var request = URLRequest(url: original); request.httpMethod = method
            let (bytes, response) = try await session.bytes(for: request)
            guard let http = response as? HTTPURLResponse, webURL(http.url) else { throw PBError.invalid("无效的网页响应") }
            return (bytes, http)
        }
        let checking = action == .check
        var (bytes, response) = try await fetch(checking ? "HEAD" : "GET")
        if checking && [400, 403, 405, 501].contains(response.statusCode) {
            (bytes, response) = try await fetch("GET")
        }
        let code = response.statusCode
        let status = String(cString: pb_http_status(Int32(code))) + " · HTTP \(code)"
        guard !checking, (200..<300).contains(code) else { return status }
        let mime = response.mimeType?.lowercased() ?? ""
        let nativePDF = mime == "application/pdf" && action == .pdf
        let isHTML = ["text/html", "application/xhtml+xml"].contains(mime)
        guard isHTML || mime == "text/plain" || nativePDF else { throw PBError.invalid("此内容类型无法保存为\(action.label)") }
        guard response.expectedContentLength <= byteLimit else { throw PBError.invalid("网页超过 2 MB") }
        var data = Data()
        for try await byte in bytes {
            guard data.count < byteLimit else { throw PBError.invalid("网页超过 2 MB") }
            data.append(byte)
        }
        try Task.checkCancellation()
        guard let directory else { throw PBError.invalid("请选择保存位置") }
        let safe = item.title.components(separatedBy: CharacterSet(charactersIn: "/\\:*?\"<>|").union(.controlCharacters)).joined(separator: "_")
        let name = "\(index + 1)-" + String(safe.prefix(40)) + "." + action.rawValue
        let target = directory.appendingPathComponent(name)
        guard !FileManager.default.fileExists(atPath: target.path) else { throw PBError.invalid("文件已存在") }
        let imageFolder = "images-" + UUID().uuidString
        let sidecar = directory.appendingPathComponent(imageFolder)
        var committed = false
        defer { if !committed && action == .md { try? FileManager.default.removeItem(at: sidecar) } }
        var missing = 0, usageChecked = true
        if nativePDF {
            guard data.starts(with: Data("%PDF-".utf8)) else { throw PBError.invalid("网页未返回有效的 PDF") }
        } else {
            let text = try decode(data, charset: response.textEncodingName)
            let source = response.url!.absoluteString
            let page = text.utf8CString.withUnsafeBufferPointer {
                pb_archive_new(action.rawValue, item.title, source, $0.baseAddress, $0.count - 1, isHTML ? 1 : 0)
            }
            guard let page else { throw PBError.invalid("没有可保存的静态正文") }
            defer { pb_archive_free(page) }
            let resources = URLSession(configuration: config, delegate: PageRedirects(document: source), delegateQueue: nil)
            defer { resources.invalidateAndCancel() }
            try await loadResources(page, session: resources)
            guard let output = pb_archive_finish(page, directory.path, imageFolder) else { throw PBError.invalid("网页或图片无法保存") }
            defer { pb_free_page(output) }
            missing = Int(pb_archive_missing(page))
            if pb_archive_needs_usage(page) != 0 {
                usageChecked = false
                if let probe = pb_archive_usage_document(page, PB_WEBKIT_SCREEN) {
                    defer { pb_free_page(probe) }
                    if let count = try await WebPagePDF.missingStyles(in: String(cString: probe)) {
                        missing += count
                        usageChecked = true
                    }
                }
            }
            let rendered = String(cString: output)
            data = action == .pdf ? try await WebPagePDF.render(rendered) : Data(rendered.utf8)
        }
        try Task.checkCancellation()
        let partial = directory.appendingPathComponent("." + UUID().uuidString + ".partial")
        defer { try? FileManager.default.removeItem(at: partial) }
        try data.write(to: partial, options: .withoutOverwriting)
        try Task.checkCancellation()
        try FileManager.default.moveItem(at: partial, to: directory.appendingPathComponent(name))
        committed = true
        let warning = missing > 0 ? "（页面使用的资源有 \(missing) 项未能保存）" : ""
        return "已保存 · " + name + warning + (usageChecked ? "" : "（未能核对样式资源）")
    }

    private static func decode(_ data: Data, charset: String?) throws -> String {
        if data.starts(with: [0xff, 0xfe]) || data.starts(with: [0xfe, 0xff]), let text = String(data: data, encoding: .utf16) { return text }
        if let charset {
            let code = CFStringConvertIANACharSetNameToEncoding(charset as CFString)
            if code != kCFStringEncodingInvalidId,
               let text = String(data: data, encoding: .init(rawValue: CFStringConvertEncodingToNSStringEncoding(code))) { return text }
        }
        if let text = String(data: data, encoding: .utf8) { return text }
        throw PBError.invalid("无法识别网页字符编码")
    }

    private static func loadResources(_ page: OpaquePointer, session: URLSession) async throws {
        var index = 0
        var total = 0
        let deadline = Date().addingTimeInterval(90)
        while index < pb_archive_count(page), total < 32 * 1024 * 1024, Date() < deadline {
            try Task.checkCancellation()
            let end = min(index + 4, pb_archive_count(page))
            let requests = (index..<end).compactMap { i -> (Int, URL)? in
                guard let address = URL(string: String(cString: pb_archive_url(page, i))) else { return nil }
                return (i, address)
            }
            await withTaskGroup(of: (Int, URL, String, Data)?.self) { group in
                for (i, url) in requests { group.addTask {
                    do {
                        var req = URLRequest(url: url)
                        req.timeoutInterval = 8
                        let (stream, response) = try await session.bytes(for: req)
                        guard let http = response as? HTTPURLResponse, (200..<300).contains(http.statusCode),
                              http.expectedContentLength <= 6 * 1024 * 1024, let resolved = http.url else { return nil }
                        var bytes = Data()
                        for try await byte in stream {
                            if bytes.count >= 6 * 1024 * 1024 || Task.isCancelled { return nil }
                            bytes.append(byte)
                        }
                        return (i, resolved, http.mimeType ?? "", bytes)
                    } catch { return nil }
                } }
                for await asset in group {
                    if let (i, url, mime, bytes) = asset {
                        total += bytes.count
                        bytes.withUnsafeBytes {
                            pb_archive_supply(page, i, url.absoluteString, mime, $0.bindMemory(to: CChar.self).baseAddress, bytes.count)
                        }
                    }
                }
            }
            index = end
        }
        try Task.checkCancellation()
    }

    // iOS Quartz 会给部分未使用的字体对象保留零偏移。仅修正本次生成的经典交叉引用表。
    static func markUnusedQuartzObjects(in generated: Data) -> Data {
        let startMarker = Data("startxref\n".utf8), signature = Data("xref\n".utf8)
        let tail = max(0, generated.count - 128)..<generated.count
        guard let marker = generated.range(of: startMarker, options: .backwards, in: tail),
              let lineEnd = generated[marker.upperBound...].firstIndex(of: 10),
              let offset = Int(String(decoding: generated[marker.upperBound..<lineEnd], as: UTF8.self)),
              (0..<marker.lowerBound).contains(offset), generated[offset...].starts(with: signature),
              let trailer = generated.range(of: Data("\ntrailer".utf8), in: offset..<marker.lowerBound) else { return generated }
        let occupied = Data("\n0000000000 00000 n ".utf8)
        let unused = Data("\n0000000000 65535 f ".utf8)
        var result = generated, cursor = offset
        while let row = result.range(of: occupied, in: cursor..<trailer.lowerBound) {
            result.replaceSubrange(row, with: unused)
            cursor = row.upperBound
        }
        return result
    }
}
