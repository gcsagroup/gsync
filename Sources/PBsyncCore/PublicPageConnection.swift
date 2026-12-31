// 助手的静态文档传输只发送无认证 GET。独立连接不共享模型密钥、站点 Cookie、缓存和代理。
import Foundation
import Darwin
import Network
import Security

/// 每条连接只解码一条 HTTP/1.x 响应。拒绝长度矛盾、半截分块和未支持的压缩结果。
struct StaticPageResponse {
    private static let bodyLimit = 2_097_152
    private static let headerLimit = 65_536
    private static let uniqueFields: Set<String> = ["content-length", "transfer-encoding", "location",
                                                     "content-type", "content-encoding"]
    let status: Int
    let headers: [String: String]
    let body: Data

    init(_ data: Data) throws {
        guard let boundary = data.range(of: Data("\r\n\r\n".utf8)),
              boundary.lowerBound - data.startIndex < Self.headerLimit,
              let header = String(data: data[..<boundary.lowerBound], encoding: .isoLatin1) else { throw PBError.damaged }
        let lines = header.components(separatedBy: "\r\n")
        let first = lines[0].split(separator: " ")
        // 状态码会传入只接受 Int32 的共享提示接口，在解析入口限定为有效的三位数。
        guard first.count >= 2, first[0] == "HTTP/1.0" || first[0] == "HTTP/1.1",
              first[1].utf8.count == 3, let code = Int(first[1]), (100...599).contains(code) else { throw PBError.damaged }
        status = code
        var fields = [String: String]()
        for line in lines.dropFirst() {
            let (name, value) = try Self.field(line)
            if fields[name] != nil && Self.uniqueFields.contains(name) { throw PBError.damaged }
            fields[name] = value
        }
        headers = fields
        guard code == 200 else { body = Data(); return }
        guard (fields["content-encoding"] ?? "identity").lowercased() == "identity" else { throw PBError.unsupported }
        // 分块时直接遍历原响应切片，避免先复制一份包含分块头的完整正文。
        let raw = data[boundary.upperBound...]
        if let transfer = fields["transfer-encoding"] {
            guard transfer.lowercased() == "chunked", fields["content-length"] == nil else { throw PBError.damaged }
            body = try Self.chunks(raw)
        } else {
            if let size = fields["content-length"] {
                guard size.utf8.allSatisfy({ (48...57).contains($0) }), Int(size) == raw.count else { throw PBError.damaged }
            }
            guard raw.count <= Self.bodyLimit else { throw PBError.quota }
            body = Data(raw)
        }
    }

    // 字段名必须是 ASCII 标记，冒号前的空白不能使长度或编码字段绕过重复检查。
    private static func field(_ line: String) throws -> (String, String) {
        guard let colon = line.firstIndex(of: ":"), colon != line.startIndex,
              !line.utf8.contains(where: { $0 == 0 || $0 == 10 || $0 == 13 }) else { throw PBError.damaged }
        let name = line[..<colon]
        guard name.utf8.allSatisfy({ byte in
            switch byte {
            case 48...57, 65...90, 97...122: return true
            default: return "!#$%&'*+-.^_`|~".utf8.contains(byte)
            }
        }) else { throw PBError.damaged }
        return (name.lowercased(), line[line.index(after: colon)...].trimmingCharacters(in: .whitespaces))
    }

    // 连接关闭后没有下一条响应。零块后只允许完整尾字段及一个结束空行，尾字段不得重定义解码依据。
    private static func validateTrailers(_ data: Data) throws {
        if data.elementsEqual([13, 10]) { return }
        guard data.count <= headerLimit, data.suffix(4).elementsEqual([13, 10, 13, 10]),
              let text = String(data: data.dropLast(4), encoding: .isoLatin1) else { throw PBError.damaged }
        for line in text.components(separatedBy: "\r\n") {
            let (name, _) = try field(line)
            guard !uniqueFields.contains(name) else { throw PBError.damaged }
        }
    }

    private static func chunks(_ raw: Data) throws -> Data {
        let end = Data("\r\n".utf8)
        var cursor = raw.startIndex, output = Data()
        while let line = raw.range(of: end, in: cursor..<raw.endIndex) {
            let size = raw[cursor..<line.lowerBound].prefix { $0 != 59 }
            guard !size.isEmpty, size.count <= 16 else { throw PBError.damaged }
            // 按字节解析十六进制，不为每个块分配字符串。逐位检查剩余额度也限制了下一步乘法的范围。
            var n = 0
            for byte in size {
                switch byte {
                case 48...57: n = n * 16 + Int(byte) - 48
                case 65...70: n = n * 16 + Int(byte) - 55
                case 97...102: n = n * 16 + Int(byte) - 87
                default: throw PBError.damaged
                }
                guard n <= bodyLimit - output.count else { throw PBError.quota }
            }
            cursor = line.upperBound
            guard n <= raw.endIndex - cursor - 2 else { throw PBError.damaged }
            if n == 0 {
                try validateTrailers(raw[cursor...])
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
