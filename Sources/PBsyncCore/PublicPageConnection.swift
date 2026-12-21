// 助手的静态文档传输只发送无认证 GET。独立连接不共享模型密钥、站点 Cookie、缓存和代理。
import Foundation
import Darwin
import Network
import Security

/// 仅解码单次 HTTP/1.1 响应。拒绝长度矛盾、半截分块和未支持的压缩结果，防止截断正文进入分析。
struct StaticPageResponse {
    let status: Int
    let headers: [String: String]
    let body: Data

    init(_ data: Data) throws {
        guard let boundary = data.range(of: Data("\r\n\r\n".utf8)), boundary.lowerBound < 65536,
              let header = String(data: data[..<boundary.lowerBound], encoding: .isoLatin1) else { throw PBError.damaged }
        let lines = header.components(separatedBy: "\r\n")
        let first = lines[0].split(separator: " ")
        guard first.count >= 2, first[0].hasPrefix("HTTP/1."), let code = Int(first[1]) else { throw PBError.damaged }
        status = code
        var fields = [String: String]()
        for line in lines.dropFirst() {
            guard let colon = line.firstIndex(of: ":") else { throw PBError.damaged }
            let name = line[..<colon].lowercased()
            let value = line[line.index(after: colon)...].trimmingCharacters(in: .whitespaces)
            if fields[name] != nil && ["content-length","transfer-encoding","location"].contains(name) { throw PBError.damaged }
            fields[name] = value
        }
        headers = fields
        guard code == 200 else { body = Data(); return }
        guard (fields["content-encoding"] ?? "identity").lowercased() == "identity" else { throw PBError.unsupported }
        let raw = Data(data[boundary.upperBound...])
        if let transfer = fields["transfer-encoding"] {
            guard transfer.lowercased() == "chunked", fields["content-length"] == nil else { throw PBError.damaged }
            body = try Self.chunks(raw)
        } else {
            if let size = fields["content-length"], Int(size) != raw.count { throw PBError.damaged }
            body = raw
        }
        guard body.count <= 2_097_152 else { throw PBError.quota }
    }

    private static func chunks(_ raw: Data) throws -> Data {
        let end = Data("\r\n".utf8)
        var cursor = 0, output = Data()
        while let line = raw.range(of: end, in: cursor..<raw.count) {
            let size = raw[cursor..<line.lowerBound].prefix { $0 != 59 }
            guard !size.isEmpty, size.count <= 16, let n = Int(String(decoding: size, as: UTF8.self), radix: 16),
                  n >= 0, n <= raw.count - line.upperBound - 2 else { throw PBError.damaged }
            cursor = line.upperBound
            if n == 0 {
                guard raw[cursor...].starts(with: end) || raw[cursor...].suffix(4).elementsEqual([13,10,13,10]) else { throw PBError.damaged }
                return output
            }
            output.append(raw[cursor..<(cursor+n)])
            cursor += n
            guard raw[cursor...].starts(with: end) else { throw PBError.damaged }
            cursor += 2
        }
        throw PBError.damaged
    }
}

/// 每次跳转使用新实例。除 DNS 查询外，所有可变状态只在 queue 上操作，超时、取消和正常结束只恢复一次。
final class PublicPageConnection: @unchecked Sendable {
    private let queue = DispatchQueue(label: "org.gcsa.gsync.article")
    private var cancelled = false
    private var pending: CheckedContinuation<Data, Error>?
    private var connection: NWConnection?
    private var bytes = Data()

    static func isPublic(_ ip: String) -> Bool {
        if let address = IPv4Address(ip) {
            let b = Array(address.rawValue)
            switch (b[0], b[1]) {
            case (0,_), (10,_), (127,_), (100,64...127), (169,254), (172,16...31), (192,168), (198,18...19): return false
            default: return b[0] < 224 && ![(192,0,0),(192,0,2),(198,51,100),(203,0,113)].contains {
                $0.0 == Int(b[0]) && $0.1 == Int(b[1]) && $0.2 == Int(b[2])
            }
            }
        }
        guard let address = IPv6Address(ip) else { return false }
        let b = Array(address.rawValue)
        return b[0] & 0xe0 == 0x20 && !b.starts(with: [0x20,0x02]) && !b.starts(with: [0x20,0x01,0x0d,0xb8])
    }

    /// 只把已核验的数值地址交给 Network，避免第二次 DNS 查询改变目标。混有私网地址时整站拒绝。
    static func resolve(_ name: String) async throws -> [String] {
        guard !name.contains("%"), !name.utf8.contains(0) else { throw PBError.unauthorized }
        return try await withCheckedThrowingContinuation { continuation in
            DispatchQueue.global(qos: .utility).async {
                var hints = addrinfo()
                hints.ai_socktype = SOCK_STREAM
                var result: UnsafeMutablePointer<addrinfo>?
                guard getaddrinfo(name, nil, &hints, &result) == 0, let head = result else {
                    continuation.resume(throwing: PBError.unavailable); return
                }
                defer { freeaddrinfo(head) }
                var values = [String]()
                while let entry = result {
                    let ai = entry.pointee
                    var buffer = [CChar](repeating: 0, count: Int(NI_MAXHOST))
                    guard getnameinfo(ai.ai_addr, ai.ai_addrlen, &buffer, socklen_t(NI_MAXHOST), nil, 0, NI_NUMERICHOST) == 0,
                          isPublic(String(cString: buffer)) else {
                        continuation.resume(throwing: PBError.unauthorized); return
                    }
                    values.append(String(cString: buffer))
                    result = ai.ai_next
                }
                continuation.resume(returning: values)
            }
        }
    }

    func get(_ url: URL, name: String, addresses: [String], deadline: DispatchTime) async throws -> StaticPageResponse {
        guard let parts = URLComponents(url: url, resolvingAgainstBaseURL: true),
              let port = UInt16(exactly: parts.port ?? 443), port != 0, let endpoint = NWEndpoint.Port(rawValue: port),
              let ip = addresses.first, Self.isPublic(ip) else { throw PBError.unauthorized }
        let host = (name.contains(":") ? "[\(name)]" : name) + (port == 443 ? "" : ":\(port)")
        let path = (parts.percentEncodedPath.isEmpty ? "/" : parts.percentEncodedPath) + (parts.percentEncodedQuery.map { "?" + $0 } ?? "")
        let request = Data("GET \(path) HTTP/1.1\r\nHost: \(host)\r\nAccept-Encoding: identity\r\nConnection: close\r\n\r\n".utf8)
        try Task.checkCancellation()
        guard deadline > .now() else { throw PBError.unavailable }
        let data: Data = try await withTaskCancellationHandler(operation: {
            try await withCheckedThrowingContinuation { continuation in
                queue.async {
                    self.pending = continuation
                    if self.cancelled { self.finish(.failure(CancellationError())); return }
                    let tls = NWProtocolTLS.Options()
                    sec_protocol_options_set_tls_server_name(tls.securityProtocolOptions, name)
                    let link = NWConnection(host: NWEndpoint.Host(ip), port: endpoint, using: NWParameters(tls: tls, tcp: NWProtocolTCP.Options()))
                    self.connection = link
                    link.stateUpdateHandler = { [weak self] state in
                        if case .failed = state { self?.finish(.failure(PBError.unavailable)) }
                    }
                    link.start(queue: self.queue)
                    link.send(content: request, completion: .contentProcessed { [weak self] error in
                        if error != nil { self?.finish(.failure(PBError.unavailable)) }
                        else { self?.receive() }
                    })
                    self.queue.asyncAfter(deadline: deadline) { [weak self] in self?.finish(.failure(PBError.unavailable)) }
                }
            }
        }, onCancel: {
            // 取消可能先于安装 continuation 抵达串行队列，此时仍须阻止后续建连。
            self.queue.async {
                self.cancelled = true
                self.finish(.failure(CancellationError()))
            }
        })
        try Task.checkCancellation()
        return try StaticPageResponse(data)
    }

    private func receive() {
        connection?.receive(minimumIncompleteLength: 1, maximumLength: 65536) { [weak self] data, _, done, error in
            guard let self, pending != nil else { return }
            if let data { bytes.append(data) }
            if bytes.count > 2_228_224 || error != nil { finish(.failure(PBError.unavailable)) }
            else if done { finish(.success(bytes)) }
            else { receive() }
        }
    }

    private func finish(_ result: Result<Data, Error>) {
        connection?.cancel(); connection = nil
        pending?.resume(with: result); pending = nil
    }
}
