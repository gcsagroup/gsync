import PDFKit
import WebKit

@MainActor
enum WebPagePDF {
    @MainActor private final class MissingAssets: NSObject, WKURLSchemeHandler {
        var used = Set<Int>()
        var checked = false
        func webView(_ webView: WKWebView, start task: WKURLSchemeTask) {
            if let url = task.request.url, url.host == "missing" {
                if url.lastPathComponent == "check" { checked = true }
                else if let id = Int(url.lastPathComponent) { used.insert(id) }
            }
            task.didFailWithError(URLError(.fileDoesNotExist))
        }
        func webView(_ webView: WKWebView, stop task: WKURLSchemeTask) {}
    }

    static func missingStyles(in probe: String) async throws -> Int? {
        let configuration = WKWebViewConfiguration()
        configuration.websiteDataStore = .nonPersistent()
        let assets = MissingAssets()
        configuration.setURLSchemeHandler(assets, forURLScheme: "pb-asset")
        let view = WKWebView(frame: CGRect(x: 0, y: 0, width: 960, height: 900), configuration: configuration)
        defer { view.stopLoading() }
        guard view.loadHTMLString(probe, baseURL: nil) != nil else { return nil }
        let deadline = Date().addingTimeInterval(10)
        while Date() < deadline {
            try Task.checkCancellation()
            if (try? await view.evaluateJavaScript("!!window.pbArchiveUsage")) as? Bool == true {
                return assets.checked ? assets.used.count : nil
            }
            try await Task.sleep(for: .milliseconds(60))
        }
        return nil
    }

    // 在当前屏幕排版中寻找分页位置，优先避开文字行和图片。
    private static let pageBounds = """
    (() => {
      const doc = document.documentElement, body = document.body;
      const w = Math.ceil(Math.max(doc.clientWidth, doc.scrollWidth, body.scrollWidth));
      const h = Math.ceil(Math.max(doc.scrollHeight, body.scrollHeight));
      const step = Math.ceil(w * 842 / 595);
      if (!w || !h || Math.ceil(h / step) > 1000) return [];
      const spans = [];
      function add(rect) {
        if (rect.height > 0 && rect.height < step && rect.bottom > 0) spans.push([rect.top, rect.bottom]);
      }
      const walker = document.createTreeWalker(body, NodeFilter.SHOW_TEXT);
      const range = document.createRange();
      for (let node; (node = walker.nextNode()) && spans.length < 50000;) {
        if (!node.textContent.trim()) continue;
        range.selectNodeContents(node);
        for (const rect of range.getClientRects()) add(rect);
      }
      for (const img of document.images) add(img.getBoundingClientRect());
      spans.sort((a, b) => a[0] - b[0]);
      const bands = [];
      for (const [a, b] of spans) {
        const last = bands[bands.length - 1];
        if (last && a < last[1]) last[1] = Math.max(last[1], b);
        else bands.push([a, b]);
      }
      const result = [w, 0];
      for (let y = 0; y < h;) {
        let end = Math.min(y + step, h);
        if (end < h) {
          const band = bands.find(([a, b]) => a < end && b > end);
          if (band && band[0] - y >= step * .78) end = Math.floor(band[0]);
        }
        result.push(end);
        y = end;
      }
      return result;
    })()
    """

    static func render(_ html: String) async throws -> Data {
        let configuration = WKWebViewConfiguration()
        configuration.websiteDataStore = .nonPersistent()
        configuration.defaultWebpagePreferences.allowsContentJavaScript = false
        let view = WKWebView(frame: CGRect(x: 0, y: 0, width: 960, height: 900), configuration: configuration)
        defer { view.stopLoading() }
        guard view.loadHTMLString(html, baseURL: nil) != nil else { throw PBError.invalid("无法打开离线网页") }
        let deadline = Date().addingTimeInterval(30)
        let ready = "document.readyState === 'complete' && !!document.body && document.fonts.status === 'loaded' && [...document.images].every(i=>i.complete)"
        var loaded = false
        while Date() < deadline {
            try Task.checkCancellation()
            if !view.isLoading,
               (try? await view.evaluateJavaScript(ready, in: nil, contentWorld: .defaultClient)) as? Bool == true {
                loaded = true
                break
            }
            try await Task.sleep(for: .milliseconds(80))
        }
        guard loaded else { throw PBError.invalid("网页排版超时") }
        let layout = try await view.evaluateJavaScript(pageBounds, in: nil, contentWorld: .defaultClient)
        guard let bounds = layout as? [Double], bounds.count >= 3, bounds.count <= 1003 else {
            throw PBError.invalid("网页分页失败")
        }
        let document = PDFDocument()
        for index in 2..<bounds.count {
            try Task.checkCancellation()
            let config = WKPDFConfiguration()
            config.rect = CGRect(x: 0, y: bounds[index - 1], width: bounds[0], height: bounds[index] - bounds[index - 1])
            let data = try await view.pdf(configuration: config)
            guard let slice = PDFDocument(data: data), let page = slice.page(at: 0) else {
                throw PBError.invalid("无法读取网页 PDF 分页")
            }
            document.insert(page, at: document.pageCount)
        }
        guard let result = document.dataRepresentation() else { throw PBError.invalid("网页 PDF 写入失败") }
        return BookmarkWeb.markUnusedQuartzObjects(in: result)
    }
}
