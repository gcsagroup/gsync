import Foundation
import CoreText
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
    func urlSession(_ session: URLSession, task: URLSessionTask, willPerformHTTPRedirection response: HTTPURLResponse,
                    newRequest request: URLRequest, completionHandler: @escaping (URLRequest?) -> Void) {
        let downgrade = response.url?.scheme?.lowercased() == "https" && request.url?.scheme?.lowercased() == "http"
        completionHandler(webURL(request.url) && !downgrade ? request : nil)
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
        if nativePDF {
            guard data.starts(with: Data("%PDF-".utf8)) else { throw PBError.invalid("网页未返回有效的 PDF") }
        } else {
            let text = try decode(data, charset: response.textEncodingName)
            let source = response.url!.absoluteString
            let utf8 = text.utf8CString
            let output = utf8.withUnsafeBufferPointer { buffer in
                pb_read_page(action.rawValue, item.title, source, buffer.baseAddress, buffer.count - 1, isHTML ? 1 : 0)
            }
            guard let output else { throw PBError.invalid("没有可保存的静态正文") }
            defer { pb_free_page(output) }
            let rendered = String(cString: output)
            data = action == .pdf ? try makePDF(rendered) : Data(rendered.utf8)
        }
        guard let directory else { throw PBError.invalid("请选择保存位置") }
        let safe = item.title.components(separatedBy: CharacterSet(charactersIn: "/\\:*?\"<>|").union(.controlCharacters)).joined(separator: "_")
        let name = "\(index + 1)-" + String(safe.prefix(40)) + "." + action.rawValue
        try Task.checkCancellation()
        let partial = directory.appendingPathComponent("." + UUID().uuidString + ".partial")
        defer { try? FileManager.default.removeItem(at: partial) }
        try data.write(to: partial, options: .withoutOverwriting)
        try Task.checkCancellation()
        try FileManager.default.moveItem(at: partial, to: directory.appendingPathComponent(name))
        return "已保存 · " + name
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

    private static func makePDF(_ text: String) throws -> Data {
        let result = NSMutableData()
        var bounds = CGRect(x: 0, y: 0, width: 595, height: 842)
        guard let consumer = CGDataConsumer(data: result),
              let context = CGContext(consumer: consumer, mediaBox: &bounds, nil) else { throw PBError.invalid("无法生成 PDF") }
        let font = CTFontCreateWithName("Helvetica" as CFString, 12, nil)
        let string = NSAttributedString(string: text, attributes: [.init(kCTFontAttributeName as String): font])
        let frames = CTFramesetterCreateWithAttributedString(string)
        let area = CGPath(rect: bounds.insetBy(dx: 42, dy: 44), transform: nil)
        var start = 0
        while start < string.length {
            try Task.checkCancellation()
            let frame = CTFramesetterCreateFrame(frames, CFRange(location: start, length: 0), area, nil)
            let count = CTFrameGetVisibleStringRange(frame).length
            guard count > 0 else { throw PBError.invalid("PDF 分页失败") }
            context.beginPDFPage(nil); CTFrameDraw(frame, context); context.endPDFPage()
            start += count
        }
        context.closePDF()
        #if os(iOS)
        return markUnusedQuartzObjects(in: result as Data)
        #else
        return result as Data
        #endif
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
