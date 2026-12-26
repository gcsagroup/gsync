// iOS 仅在本地文件解锁期间运行同步。后台任务独占第二个数据库连接，不阻塞编辑器。
#if os(iOS)
import SwiftUI
import PBsyncCore

/// 同步授权与直连账号分开，只保存服务器凭据和远端专用密钥，主密码不进入钥匙串。
struct MobileSyncTarget: Codable {
    var address = "", user = "", access = ""
    var key = Data()

    func normalized() throws -> Self {
        var value = self
        value.user = user.trimmingCharacters(in: .whitespacesAndNewlines)
        let text = address.trimmingCharacters(in: .whitespacesAndNewlines)
        // 此处只整理表单，直连、首次同步和已保存的地址都由 AppleDAV 在创建请求前检查私网范围。
        guard let url = URLComponents(string: text), let host = url.host, !host.isEmpty,
              url.user == nil, url.password == nil, url.fragment == nil, url.query == nil,
              let scheme = url.scheme?.lowercased(), ["http", "https"].contains(scheme)
        else { throw PBError.invalid("请输入完整的服务器地址，包含 https:// 或 http://。") }
        value.address = text.hasSuffix("/") ? text : text + "/"
        return value
    }
}

@MainActor final class MobileVaultSync: ObservableObject {
    @Published private(set) var address = ""
    @Published private(set) var busy = false
    @Published private(set) var errorText = ""
    @Published private(set) var completed: Date?
    private weak var owner: UnifiedVaultModel?
    private var account = "", identity = ""
    private var connection: UnifiedVaultSession?
    private var work: Task<Void, Never>?
    private var timer: Task<Void, Never>?
    private var editedDuringTransfer = false

    /// 只从打开时的库身份和文件盐定位授权，同路径替换、另存的备份均不能继承原绑定。
    func start(_ owner: UnifiedVaultModel, location: VaultLocation, identity: String) {
        stop()
        self.owner = owner
        self.identity = identity
        account = "vault.sync." + Crypto.digest(Data((location.display + "\0" + identity).utf8))
        do {
            if let target = try binding() {
                address = target.address
                now()
            }
        } catch { errorText = "无法读取登录信息，请解锁设备后重试。" }
    }

    private func binding() throws -> MobileSyncTarget? {
        guard let data = try Keychain.read(account: account, allowInteraction: false) else { return nil }
        let target = try JSONDecoder().decode(MobileSyncTarget.self, from: data).normalized()
        guard target.key.count == 32 else { throw PBError.damaged }
        return target
    }

    /// 先撤销网络任务，异步等连接退出，旧任务的回调不能覆盖新解锁的页面。
    func stop() {
        timer?.cancel(); work?.cancel()
        timer = nil; work = nil
        if let connection { Task { await connection.lock() } }
        connection = nil; owner = nil
        account = ""; identity = ""; address = ""; errorText = ""; completed = nil
        busy = false; editedDuringTransfer = false
    }

    private func local() async throws -> UnifiedVaultSession {
        if let connection { return connection }
        guard let session = owner?.session, let file = owner?.recent, !file.remote else { throw PBError.locked }
        let data = try await session.perform("deviceKey", request: Data("{}".utf8))
        try Task.checkCancellation()
        let key = try JSONDecoder().decode(String.self, from: data)
        let opened = try await file.open(password: key, deviceKey: true)
        let result = try await opened.perform("syncIdentity", request: Data("{}".utf8))
        try Task.checkCancellation()
        guard try JSONDecoder().decode(String.self, from: result) == identity else { throw PBError.conflict }
        connection = opened
        return opened
    }

    /// 探测、确认和定时交换串行执行。编辑发生在传输中时仅追加一轮，避免遗漏最后一次修改。
    private func run(failed: ((String) -> Void)? = nil, _ action: @escaping @MainActor () async throws -> Void) {
        guard owner != nil, !busy else { return }
        timer?.cancel()
        busy = true; errorText = ""
        work = Task {
            do { try await action() }
            catch {
                guard !Task.isCancelled else { return }
                // 初次连接失败仅反馈给当前表单。取消或返回后，错误不应污染自动同步状态。
                let message = MobileVaultFeedback.message(for: error, fallback: "同步未完成，请检查网络和服务器设置。")
                if let failed { failed(message) } else { errorText = message }
            }
            guard !Task.isCancelled else { return }
            busy = false
            if !address.isEmpty {
                schedule(editedDuringTransfer ? 800 : (errorText.isEmpty ? 20_000 : 30_000))
            }
            editedDuringTransfer = false
        }
    }

    /// 只读检查后再转入主密码确认。无论哪一步失败，都由当前表单处理提示。
    func inspect(_ input: MobileSyncTarget, failed: @escaping (String) -> Void,
                 done: @escaping (MobileSyncTarget, Bool) -> Void) {
        run(failed: failed) { [self] in
            let target = try input.normalized()
            let db = try await local()
            let result = try await db.synchronize(.inspect, address: target.address, user: target.user, access: target.access)
            try Task.checkCancellation()
            done(target, result.flag)
        }
    }

    /// 交换成功并保存授权后才关闭表单，失败不把主密码写入授权。
    func connect(_ target: MobileSyncTarget, existing: Bool, credential: String,
                 failed: @escaping (String) -> Void, done: @escaping () -> Void) {
        run(failed: failed) { [self] in
            let db = try await local()
            let result = try await db.synchronize(existing ? .connect : .initialize, address: target.address,
                                                  user: target.user, access: target.access, credential: credential)
            try Task.checkCancellation()
            guard let key = result.key else { throw PBError.damaged }
            var saved = target
            saved.key = key
            if result.flag { owner?.refreshImported() }
            try Keychain.save(JSONEncoder().encode(saved), account: account)
            address = saved.address; completed = Date()
            done()
        }
    }

    func unlink() {
        guard !busy else { return }
        do {
            try Keychain.remove(account: account)
            timer?.cancel()
            if let connection { Task { await connection.lock() } }
            connection = nil; address = ""; completed = nil; errorText = ""
        } catch { errorText = "未能断开同步，请重试。" }
    }

    func edited() {
        if busy { editedDuringTransfer = true }
        else if !address.isEmpty { schedule(800) }
    }

    private func schedule(_ milliseconds: Int) {
        timer?.cancel()
        timer = Task { [weak self] in
            do { try await Task.sleep(for: .milliseconds(milliseconds)) } catch { return }
            self?.now()
        }
    }

    func now() {
        run { [self] in
            guard let target = try binding() else { throw PBError.unauthorized }
            let db = try await local()
            let result = try await db.synchronize(.resume, address: target.address, user: target.user,
                                                  access: target.access, credential: target.key.base64EncodedString())
            try Task.checkCancellation()
            completed = Date()
            if result.flag { owner?.refreshImported() }
        }
    }
}
#endif
