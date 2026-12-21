// Apple 会话串行拥有原生保险库；安全作用域在 SQLite 关闭后释放。WebDAV 会话不接收本地路径。
import Foundation
import CryptoKit
import UnifiedVault
import VaultFormat

public actor UnifiedVaultSession {
    private var handle: OpaquePointer?
    private var scope: URL?
    private static func configure() throws {
        let schema = try VaultSchema.load()
        pb_configure(schema) { seal, key, input, count, context, output, capacity in
            guard let key, let context, let input else { return 0 }
            do {
                let secret = SymmetricKey(data: Data(bytes: key, count: 32))
                let body = Data(bytes: input, count: count), aad = Data(String(cString: context).utf8)
                let result = try seal != 0 ? Crypto.seal(body, key: secret, context: aad) : Crypto.open(body, key: secret, context: aad)
                guard result.count == capacity else { return 0 }
                if capacity > 0 { guard let output else { return 0 }; result.copyBytes(to: output, count: capacity) }
                return 1
            } catch { return 0 }
        }
    }
    private static func failure(_ buffer: PBBuffer) -> PBError {
        defer { pb_release(buffer) }
        guard let p = buffer.data else { return .unavailable }
        return .invalid(String(decoding: UnsafeBufferPointer(start: p, count: buffer.size), as: UTF8.self))
    }
    /// 打开或独占创建选中的文件；scopeURL 可为文档提供器授权的父目录。
    public init(file: URL, scopeURL: URL, password: String, create: Bool, deviceKey: Bool = false) throws {
        try Self.configure()
        let access = scopeURL.startAccessingSecurityScopedResource()
        var error = PBBuffer()
        guard let opened = pb_local(file.path, password, deviceKey ? 2 : (create ? 1 : 0), &error) else {
            if access { scopeURL.stopAccessingSecurityScopedResource() }
            throw Self.failure(error)
        }
        handle = opened
        scope = access ? scopeURL : nil
    }
    /// 只通过在线清单解锁，网络故障和密码错误均不会转入本地存储。
    public init(address: String, user: String, access: String, password: String, create: Bool, recovery: Bool = false) throws {
        try Self.configure()
        var error = PBBuffer()
        guard let opened = pb_remote(address, user, access, password, recovery ? 2 : (create ? 1 : 0), &error) else { throw Self.failure(error) }
        handle = opened
    }
    /// 新建直接领取一次；已有库需重新输入主密码。仅由串行会话提取，原生副本在返回前擦除。
    public func recoveryKey(verifying password:String?=nil) throws -> String {
        guard let handle else { throw PBError.locked }
        if let password {
            var error=PBBuffer()
            guard pb_verify_recovery_password(handle,password,&error)==1 else { throw Self.failure(error) }
        }
        let buffer=pb_take_recovery_key(handle)
        guard let bytes=buffer.data else { throw PBError.unavailable }
        defer { pb_release(buffer) }
        guard buffer.size==32 else { throw PBError.damaged }
        var key=Data(bytes:bytes,count:buffer.size)
        defer { key.resetBytes(in:0..<key.count) }
        return key.base64EncodedString()
    }
    deinit { if let handle { pb_close(handle) }; scope?.stopAccessingSecurityScopedResource() }
    public func lock() {
        if let handle { pb_close(handle) }
        handle = nil
        scope?.stopAccessingSecurityScopedResource()
        scope = nil
    }
    /// 同步操作只在独立的本地连接执行，检查不写入，续传禁止重建。
    public enum SyncStep: Int32, Sendable { case inspect, connect, initialize, resume }

    /// 检查时标志表示已存在，其余步骤表示本地列表发生改变。仅绑定成功时返回远端授权。
    public func synchronize(_ step: SyncStep, address: String, user: String, access: String,
                            credential: String = "") throws -> (flag: Bool, key: Data?) {
        guard let handle else { throw PBError.locked }
        guard ![address, user, access, credential].contains(where: { $0.contains("\0") }) else {
            throw PBError.invalid("连接信息包含无效字符。")
        }
        var key = PBBuffer(), error = PBBuffer()
        defer { pb_release(key) }
        let result = pb_sync(handle, step.rawValue, address, user, access, credential,
                             { Task.isCancelled ? 1 : 0 }, &key, &error)
        guard result != 0 else { throw Self.failure(error) }
        try Task.checkCancellation()
        if step == .connect || step == .initialize {
            guard key.size == 32, let bytes = key.data else { throw PBError.damaged }
            return (result == 2, Data(bytes: bytes, count: key.size))
        }
        return (result == 2, nil)
    }

    /// 编解码仅发生在 Swift/C++ 的内存边界。原生层负责磁盘格式、ETag 与站点授权范围。
    public func perform(_ operation: String, request: Data) throws -> Data {
        guard let handle else { throw PBError.locked }
        guard let text = String(data: request, encoding: .utf8) else { throw PBError.damaged }
        var result = PBBuffer(), error = PBBuffer()
        guard pb_call(handle, operation, text, &result, &error) == 1 else { throw Self.failure(error) }
        defer { pb_release(result) }
        guard let bytes = result.data else { throw PBError.damaged }
        return Data(bytes: bytes, count: result.size)
    }
}
