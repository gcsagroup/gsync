// macOS 首页只读检查 WebDAV。访问凭据仅随本次连接传给原生会话，主密码不参与服务器检查。
#if os(macOS)
import Foundation
import PBsyncCore

struct DesktopVaultServer: Sendable {
    enum Directory: Equatable { case existing, empty }
    enum Failure: String, Error {
        case address = "请输入 HTTPS WebDAV 目录或本机回环地址。"
        case credentials = "请核对服务器用户名和密码。"
        case denied = "当前账号无权访问此目录。"
        case missing = "找不到目录，请检查服务器地址。"
        case occupied = "此目录已有其他内容，请选择保险库目录或空目录。"
        case invalid = "无法确认目录内容，请检查 WebDAV 地址。"
        case unavailable = "无法连接服务器，请检查地址和网络。"
    }

    let location: VaultLocation
    let user: String
    let access: String
    let remember: Bool
    private let directory: URL

    /// 与 Apple 原生传输层保持同一地址边界。凭据单独传递，不能写入最近位置或地址栏。
    init(address: String, user: String, access: String, remember: Bool) throws {
        let address = address.trimmingCharacters(in: .whitespacesAndNewlines)
        guard let url = URL(string: address), let host = url.host?.lowercased(), !host.isEmpty,
              url.user == nil, url.password == nil, url.query == nil, url.fragment == nil,
              url.scheme?.lowercased() == "https" ||
                (url.scheme?.lowercased() == "http" && ["localhost", "127.0.0.1", "[::1]", "::1"].contains(host))
        else { throw Failure.address }
        guard !user.contains(":"), !user.contains("\0"), !access.contains("\0") else { throw Failure.credentials }
        directory = url.hasDirectoryPath ? url : url.appendingPathComponent("")
        location = VaultLocation(display: address, permission: nil)
        self.user = user
        self.access = access
        self.remember = remember
    }

    /// 先读取清单状态。只有明确的 404 才检查目录，禁止根据认证失败或错误正文推断可以创建。
    func inspect() async throws -> Directory {
        let config = URLSessionConfiguration.ephemeral
        config.urlCache = nil
        config.httpCookieStorage = nil
        config.urlCredentialStorage = nil
        config.timeoutIntervalForRequest = 30
        config.timeoutIntervalForResource = 90
        let session = URLSession(configuration: config, delegate: NoRedirect(), delegateQueue: nil)
        defer { session.invalidateAndCancel() }
        do {
            return try await inspect { request in
                let (bytes, response) = try await session.bytes(for: request)
                guard let http = response as? HTTPURLResponse else { throw Failure.invalid }
                defer { bytes.task.cancel() }
                // 只需清单状态和目录 XML。提前停止读取清单，限制错误目录的响应大小。
                var data = Data()
                if request.httpMethod == "PROPFIND" && http.statusCode == 207 {
                    for try await byte in bytes {
                        guard data.count < 8 * 1024 * 1024 else { throw Failure.invalid }
                        data.append(byte)
                    }
                }
                return (http.statusCode, data)
            }
        } catch let failure as Failure {
            throw failure
        } catch {
            throw Failure.unavailable
        }
    }

    /// 清单存在时不要求列目录权限，404 时必须独立确认目录可访问且为空。检查过程中不能发出写请求。
    func inspect(send: (URLRequest) async throws -> (Int, Data)) async throws -> Directory {
        let (manifest, _) = try await send(request(manifest: true))
        try Self.validateAccess(manifest)
        if manifest == 200 { return .existing }
        guard manifest == 404 else { throw Failure.invalid }
        let (listing, data) = try await send(request(manifest: false))
        try Self.validateAccess(listing)
        if listing == 404 { throw Failure.missing }
        guard listing == 207 else { throw Failure.invalid }
        try checkEmptyDirectory(data)
        return .empty
    }

    /// 保护授权头，不允许把登录信息带到重定向目标。
    private final class NoRedirect: NSObject, URLSessionTaskDelegate {
        func urlSession(_ session: URLSession, task: URLSessionTask,
                        willPerformHTTPRedirection response: HTTPURLResponse, newRequest request: URLRequest,
                        completionHandler: @escaping (URLRequest?) -> Void) {
            completionHandler(nil)
        }
    }

    private func request(manifest: Bool) -> URLRequest {
        var request = URLRequest(url: manifest ? directory.appendingPathComponent("manifest.pbv") : directory)
        let credentials = Data("\(user):\(access)".utf8).base64EncodedString()
        request.setValue("Basic " + credentials, forHTTPHeaderField: "Authorization")
        request.setValue("no-store", forHTTPHeaderField: "Cache-Control")
        if !manifest {
            request.httpMethod = "PROPFIND"
            request.setValue("1", forHTTPHeaderField: "Depth")
            request.setValue("application/xml; charset=utf-8", forHTTPHeaderField: "Content-Type")
            request.httpBody = Data(#"<d:propfind xmlns:d="DAV:"><d:prop><d:resourcetype/></d:prop></d:propfind>"#.utf8)
        }
        return request
    }

    private static func validateAccess(_ status: Int) throws {
        switch status {
        case 401: throw Failure.credentials
        case 403: throw Failure.denied
        default: break
        }
    }

    /// 不能复用旧格式只返回特定文件名的 list。目录必须只包含自身，其他文件、子目录和异常响应均禁止创建。
    func checkEmptyDirectory(_ data: Data) throws {
        guard let xml = String(data: data, encoding: .utf8), !xml.contains("<!DOCTYPE"), !xml.contains("\0"),
              let document = try? XMLDocument(xmlString: xml, options: .nodeLoadExternalEntitiesNever),
              let root = document.rootElement(), root.uri == "DAV:", root.localName == "multistatus"
        else { throw Failure.invalid }
        let rows = root.elements(forLocalName: "response", uri: "DAV:")
        guard !rows.isEmpty else { throw Failure.invalid }
        guard rows.count == 1 else { throw Failure.occupied }
        let hrefs = rows[0].elements(forLocalName: "href", uri: "DAV:")
        guard hrefs.count == 1, let path = hrefs[0].stringValue?.trimmingCharacters(in: .whitespacesAndNewlines),
              !path.isEmpty, !path.hasPrefix("//"), !path.contains("\\"),
              let item = URL(string: path, relativeTo: directory)?.absoluteURL,
              item.scheme?.lowercased() == directory.scheme?.lowercased(), item.host?.lowercased() == directory.host?.lowercased(),
              item.port == directory.port, item.user == nil, item.password == nil, item.query == nil, item.fragment == nil,
              item.path == directory.path else { throw Failure.invalid }
        // 207 也能封装逐项的 403/404。只有成功读取目标集合的类型才能把它视作空目录。
        let properties = rows[0].elements(forLocalName: "propstat", uri: "DAV:")
        let collection = properties.contains { entry in
            let status = entry.elements(forLocalName: "status", uri: "DAV:").first?.stringValue ?? ""
            guard status.split(separator: " ").dropFirst().first == "200",
                  let property = entry.elements(forLocalName: "prop", uri: "DAV:").first,
                  let type = property.elements(forLocalName: "resourcetype", uri: "DAV:").first else { return false }
            return !type.elements(forLocalName: "collection", uri: "DAV:").isEmpty
        }
        guard collection else { throw Failure.invalid }
    }
}
#endif
