// 网页检查与离线保存共用下载边界，界面不显示网络异常中的原始地址或系统诊断。
import Foundation
import WebKit
import BookmarkReader

/// 网页工具和助手阅读使用相同的中文提示，跳转失败时不要求用户理解状态码。
func webpageStatus(_ code: Int) -> String {
    (300..<400).contains(code) ? "网页跳转未完成" : String(cString: pb_http_status(Int32(code)))
}

public enum WebAction: String, CaseIterable, Sendable {
    case check, md, pdf, html
    public var label: String {
        switch self {
        case .check: return "检查链接"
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

public struct WebResourceIssue: Sendable, Identifiable {
    public let name: String
    public let url: String
    public let reason: String
    public var id: String { url }

    /// 保留原生导出结果供诊断，界面只展示失败原因，不显示网站返回的格式标识。
    public var explanation: String {
        if reason.hasPrefix("HTTP "), let divider = reason.range(of: " · ") {
            let detail = String(reason[divider.upperBound...])
            return detail == "未完成重定向" ? "网页跳转未完成" : detail
        }
        if reason.hasPrefix("不支持此资源的响应类型") || reason.hasPrefix("服务器未提供可识别") {
            return "无法识别这个文件的格式"
        }
        if reason.contains("访问策略") { return "为保护隐私，已跳过这个链接" }
        return reason == "未取得资源响应" ? "未能下载这个文件" : reason
    }
}

public struct WebExportResult: Sendable {
    public let summary: String
    public let issues: [WebResourceIssue]
    public let usageChecked: Bool

    init(_ summary: String, issues: [WebResourceIssue] = [], usageChecked: Bool = true) {
        self.summary = summary; self.issues = issues; self.usageChecked = usageChecked
    }

    public var status: String {
        let warning = issues.isEmpty ? "" : "（页面使用的资源有 \(issues.count) 项未能保存）"
        return summary + warning + (usageChecked ? "" : "（网页排版可能不完整）")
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

/// 每个归档页面独占一份额度。父任务先为整批预留上限，收齐结果后只扣实际读取的正文。
struct ArchiveResourceBudget {
    static let fileLimit = 6 * 1024 * 1024
    static let pageFailure = "网页资源总量达到 32 MB 限制"
    private(set) var remaining = 32 * 1024 * 1024

    // 先减少并发数，最后才缩小单次额度，避免把仍可完整下载的文件拆分成几份过小的配额。
    var nextBatch: (count: Int, limit: Int) {
        guard remaining > 0 else { return (0, 0) }
        let count = min(BookmarkWeb.concurrency, max(1, remaining / Self.fileLimit))
        return (count, min(Self.fileLimit, remaining))
    }

    // 下载中断时已读内容也占用额度，超限探测字节不能使余额变为负数。
    mutating func consume(_ count: Int) {
        remaining = max(0, remaining - count)
    }
}

public enum BookmarkWeb {
    public static let concurrency = 4
    private static let byteLimit = 2 * 1024 * 1024

    public static func run(_ bookmarks: [WebBookmark], action: WebAction, directory: URL?,
                           update: @escaping @Sendable (WebBookmark, String) async -> Void) async {
        await runReporting(bookmarks, action: action, directory: directory) { row, result in
            await update(row, result.status)
        }
    }

    public static func runReporting(_ bookmarks: [WebBookmark], action: WebAction, directory: URL?,
                                    update: @escaping @Sendable (WebBookmark, WebExportResult) async -> Void) async {
        await withTaskGroup(of: (WebBookmark, WebExportResult).self) { group in
            var next = bookmarks.enumerated().makeIterator()
            func enqueue() {
                guard !Task.isCancelled, let (index, item) = next.next() else { return }
                group.addTask {
                    do {
                        let message = try await process(item, index: index, action: action, directory: directory)
                        return (item, message)
                    } catch let error as URLError {
                        switch error.code {
                        case .timedOut: return (item, WebExportResult("请求超时"))
                        case .appTransportSecurityRequiresSecureConnection: return (item, WebExportResult("系统已阻止不安全的连接，请使用以 https:// 开头的网址"))
                        case .cancelled: return (item, WebExportResult("已取消"))
                        case .cannotFindHost, .dnsLookupFailed: return (item, WebExportResult("找不到这个网站，请检查网址"))
                        default: return (item, WebExportResult("无法连接网站，请检查网络"))
                        }
                    } catch let error as PBError { return (item, WebExportResult(error.localizedDescription)) }
                    catch { return (item, WebExportResult("未能保存网页，请检查保存位置和剩余空间")) }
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

    private static func process(_ item: WebBookmark, index: Int, action: WebAction, directory: URL?) async throws -> WebExportResult {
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
            guard let http = response as? HTTPURLResponse, webURL(http.url) else { throw PBError.invalid("无法读取网页内容") }
            return (bytes, http)
        }
        let checking = action == .check
        var (bytes, response) = try await fetch(checking ? "HEAD" : "GET")
        if checking && [400, 403, 405, 501].contains(response.statusCode) {
            (bytes, response) = try await fetch("GET")
        }
        let code = response.statusCode
        let status = webpageStatus(code)
        guard !checking, (200..<300).contains(code) else { return WebExportResult(status) }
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
        var issues: [WebResourceIssue] = []
        var usageChecked = true
        if nativePDF {
            guard data.starts(with: Data("%PDF-".utf8)) else { throw PBError.invalid("下载的 PDF 文件无法打开") }
        } else {
            let text = try decode(data, charset: response.textEncodingName)
            let source = response.url!.absoluteString
            let page = text.utf8CString.withUnsafeBufferPointer {
                pb_archive_new(action.rawValue, item.title, source, $0.baseAddress, $0.count - 1, isHTML ? 1 : 0)
            }
            guard let page else { throw PBError.invalid("没有找到可保存的正文") }
            defer { pb_archive_free(page) }
            let resources = URLSession(configuration: config, delegate: PageRedirects(document: source), delegateQueue: nil)
            defer { resources.invalidateAndCancel() }
            try await loadResources(page, session: resources, source: source)
            guard let output = pb_archive_finish(page, directory.path, imageFolder) else { throw PBError.invalid("网页或图片无法保存") }
            defer { pb_free_page(output) }
            if pb_archive_needs_usage(page) != 0 {
                usageChecked = false
                if let probe = pb_archive_usage_document(page, PB_WEBKIT_SCREEN) {
                    defer { pb_free_page(probe) }
                    if let used = try await WebPagePDF.missingStyles(in: String(cString: probe)) {
                        for id in used { pb_archive_mark_used(page, id) }
                        usageChecked = true
                    }
                }
            }
            for id in 0..<pb_archive_reference_count(page) {
                var issue = PBResourceIssue()
                if pb_archive_issue(page, id, &issue) != 0 {
                    issues.append(WebResourceIssue(name: String(cString: issue.name), url: String(cString: issue.url),
                                                   reason: String(cString: issue.reason)))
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
        return WebExportResult("已保存 · " + name, issues: issues, usageChecked: usageChecked)
    }

    // 网页导出与助手正文读取共用字符集判定。
    static func decode(_ data: Data, charset: String?) throws -> String {
        if data.starts(with: [0xff, 0xfe]) || data.starts(with: [0xfe, 0xff]), let text = String(data: data, encoding: .utf16) { return text }
        if let charset {
            let code = CFStringConvertIANACharSetNameToEncoding(charset as CFString)
            if code != kCFStringEncodingInvalidId,
               let text = String(data: data, encoding: .init(rawValue: CFStringConvertEncodingToNSStringEncoding(code))) { return text }
        }
        if let text = String(data: data, encoding: .utf8) { return text }
        throw PBError.invalid("无法读取网页文字")
    }

    private enum ResourceResponse {
        case body(URL, String, Data)
        case http(Int)
        case failed(String, consumed: Int = 0)
    }

    // 不信任声明长度，流式读取仍按当前批次的单任务额度截断。提前返回时停止对应的网络任务。
    private static func downloadResource(_ url: URL, source: String, session: URLSession, limit: Int) async -> ResourceResponse {
        var bytes = Data()
        do {
            var req = URLRequest(url: url)
            req.timeoutInterval = 8
            let (stream, response) = try await session.bytes(for: req)
            var finished = false
            defer { if !finished { stream.task.cancel() } }
            guard let http = response as? HTTPURLResponse, let resolved = http.url else { return .failed("无法下载这个文件") }
            if !(200..<300).contains(http.statusCode) {
                if (300..<400).contains(http.statusCode), let location = http.value(forHTTPHeaderField: "Location"),
                   let next = URL(string: location, relativeTo: resolved)?.absoluteURL,
                   !webURL(next) || pb_archive_accepts_url(source, next.absoluteString) == 0 ||
                   (resolved.scheme == "https" && next.scheme == "http") {
                    return .failed("为保护隐私，已停止跳转")
                }
                return .http(http.statusCode)
            }
            let reason = limit < ArchiveResourceBudget.fileLimit ? ArchiveResourceBudget.pageFailure : "资源超过 6 MB 限制"
            guard http.expectedContentLength <= limit else { return .failed(reason) }
            for try await byte in stream {
                if bytes.count >= limit { return .failed(reason, consumed: bytes.count + 1) }
                if Task.isCancelled { return .failed("已取消", consumed: bytes.count + 1) }
                bytes.append(byte)
            }
            finished = true
            return .body(resolved, http.mimeType ?? "", bytes)
        } catch let error as URLError {
            let reason: String
            switch error.code {
            case .timedOut: reason = "请求超时"
            case .cannotFindHost, .dnsLookupFailed: reason = "找不到文件所在的网站"
            case .cannotConnectToHost: reason = "无法连接文件所在的网站"
            case .notConnectedToInternet: reason = "网络未连接"
            case .httpTooManyRedirects: reason = "网页跳转次数过多"
            default: reason = "未能下载文件，请检查网络"
            }
            return .failed(reason, consumed: bytes.count)
        } catch { return .failed("未能下载文件，请稍后重试", consumed: bytes.count) }
    }

    private static func loadResources(_ page: OpaquePointer, session: URLSession, source: String) async throws {
        var index = 0
        var budget = ArchiveResourceBudget()
        let deadline = Date().addingTimeInterval(90)
        while index < pb_archive_count(page), budget.remaining > 0, Date() < deadline {
            try Task.checkCancellation()
            let batch = budget.nextBatch
            let end = min(index + batch.count, pb_archive_count(page))
            await withTaskGroup(of: (Int, ResourceResponse).self) { group in
                for i in index..<end {
                    guard let url = URL(string: String(cString: pb_archive_url(page, i))) else {
                        pb_archive_fail(page, i, "文件链接无效")
                        continue
                    }
                    group.addTask { (i, await downloadResource(url, source: source, session: session, limit: batch.limit)) }
                }
                for await (i, result) in group {
                    switch result {
                    case .body(let url, let mime, let data):
                        budget.consume(data.count)
                        data.withUnsafeBytes {
                            pb_archive_supply(page, i, url.absoluteString, mime, $0.bindMemory(to: CChar.self).baseAddress, data.count)
                        }
                    case .http(let code): pb_archive_fail_http(page, i, Int32(code))
                    case .failed(let reason, let consumed):
                        budget.consume(consumed)
                        pb_archive_fail(page, i, reason)
                    }
                }
            }
            index = end
        }
        try Task.checkCancellation()
        for i in index..<pb_archive_count(page) {
            pb_archive_fail(page, i, budget.remaining == 0 ? ArchiveResourceBudget.pageFailure : "下载超时，请重试")
        }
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
