// 应用与凭据扩展共享授权位置。远端位置仅保存地址，访问密码归系统钥匙串管理。
import Foundation

/// 保险库的完整选择身份包含系统书签及可选的目录内文件名，不能只按显示路径比较授权。
public struct VaultLocation: Codable, Sendable, Equatable {
    public var display: String
    public var permission: Data?
    public var child: String?
    public init(display:String,permission:Data?,child:String?=nil){ self.display=display; self.permission=permission; self.child=child }
    private static let recentKey = "vault.recent.v3"
    private static var sharedDefaults: UserDefaults { UserDefaults(suiteName: AppPaths.group) ?? .standard }

    /// 主应用和凭据扩展共享最近位置，读取本身不访问文件提供方或改变记录。
    public static var recent: Self? { recent(in: sharedDefaults) }

    static func recent(in defaults: UserDefaults) -> Self? {
        guard let data = defaults.data(forKey: recentKey),
              let location = try? JSONDecoder().decode(Self.self, from: data),
              location.remote || location.display.lowercased().hasSuffix(".gsync") else { return nil }
        return location
    }

    /// 仅在解锁成功后调用，避免临时选中的无效文件覆盖原记录。
    public func remember() throws { try remember(in: Self.sharedDefaults) }

    func remember(in defaults: UserDefaults) throws {
        defaults.set(try JSONEncoder().encode(self), forKey: Self.recentKey)
    }

    /// 在主线程提交已确认缺失的检查结果，忽略期间重新选择或授权的位置。只移除最近记录，不删除文件或钥匙串项。
    @MainActor public func forgetIfRecent() { forgetIfRecent(in: Self.sharedDefaults) }

    @MainActor func forgetIfRecent(in defaults: UserDefaults) {
        guard !remote, Self.recent(in: defaults) == self else { return }
        defaults.removeObject(forKey: Self.recentKey)
    }

    /// 锁屏在后台验证本地书签。只查元数据，不打开数据库或下载云端内容，远端地址不参与文件检查。
    public func isMissingLocalFile() async -> Bool {
        guard !remote else { return false }
        return await Task.detached(priority: .userInitiated) {
            do {
                let (file, scope) = try self.resolve()
                let granted = scope.startAccessingSecurityScopedResource()
                defer { if granted { scope.stopAccessingSecurityScopedResource() } }
                // 授权目录自身不可用时，不能由子文件的查询推断其已被删除。
                if self.child != nil {
                    guard let attributes = try? FileManager.default.attributesOfItem(atPath: scope.path),
                          attributes[.type] as? FileAttributeType == .typeDirectory else { return false }
                }
                return Self.isMissingItem(at: file)
            } catch {
                // 单文件书签在文件移除后可能直接报缺失。目录书签失败只说明无法定位目录。
                return self.child == nil && Self.confirmsAbsence(error)
            }
        }.value
    }

    /// 只能在有效的授权范围内检查。保留尚未下载的 iCloud 项目，绝不根据展示路径回退访问。
    static func isMissingItem(at file: URL) -> Bool {
        do {
            _ = try FileManager.default.attributesOfItem(atPath: file.path)
            return false
        } catch {
            return confirmsAbsence(error) && !FileManager.default.isUbiquitousItem(at: file)
        }
    }

    /// 授权过期、云盘离线或无法识别的错误均保留记录。不能由原生报错文本或 fileExists 的否定结果推断删除。
    static func confirmsAbsence(_ error: Error) -> Bool {
        let failure = error as NSError
        switch failure.domain {
        case NSCocoaErrorDomain:
            return failure.code == NSFileNoSuchFileError || failure.code == NSFileReadNoSuchFileError
        case NSPOSIXErrorDomain:
            return failure.code == Int(POSIXErrorCode.ENOENT.rawValue)
        default:
            return false
        }
    }

    public var remote: Bool { permission == nil }
    public static func file(_ url: URL, child: String? = nil) throws -> Self {
        let acquired = url.startAccessingSecurityScopedResource()
        defer { if acquired { url.stopAccessingSecurityScopedResource() } }
        return Self(display: (child.map { url.appendingPathComponent($0) } ?? url).path,
                    permission: try StorageConfiguration.bookmark(for: url), child: child)
    }
    public func resolve() throws -> (URL, URL) {
        guard let permission else { throw PBError.unauthorized }
        var stale = false
        #if os(macOS)
        let flags: URL.BookmarkResolutionOptions = [.withSecurityScope, .withoutUI]
        #else
        let flags: URL.BookmarkResolutionOptions = [.withoutUI]
        #endif
        let scope = try URL(resolvingBookmarkData: permission, options: flags, relativeTo: nil, bookmarkDataIsStale: &stale)
        guard !stale else { throw PBError.invalid("文件授权已失效，请重新选择保险库。") }
        return (child.map { scope.appendingPathComponent($0) } ?? scope, scope)
    }
    private var serverAccount: String { "vault.webdav." + Crypto.digest(Data(display.utf8)) }

    #if os(macOS)
    /// 桌面端决定进入连接还是解锁页时不弹钥匙串提示，也不把账号密码回填到界面。
    public func hasSavedServerLogin() async -> Bool {
        guard remote else { return false }
        return await Task.detached(priority: .userInitiated) {
            guard let data = try? Keychain.read(account: self.serverAccount, allowInteraction: false),
                  let values = try? JSONDecoder().decode([String].self, from: data) else { return false }
            return values.count == 2
        }.value
    }
    #endif

    /// 先验证口令并打开会话，再记录用户选择保存的 WebDAV 访问凭据。
    public func open(password:String,create:Bool=false,deviceKey:Bool=false,recovery:Bool=false,user:String="",access:String="",remember:Bool?=nil) async throws -> UnifiedVaultSession {
        try await Task.detached(priority:.userInitiated) {
            guard !(create && (deviceKey || recovery)) else { throw PBError.invalid("新建保险库需要设置主密码。") }
            if remote {
                guard !deviceKey else { throw PBError.unauthorized }
                var login=[user,access]
                let account = self.serverAccount
                if remember==nil && user.isEmpty && access.isEmpty, let saved=try Keychain.read(account:account) {
                    login=try JSONDecoder().decode([String].self,from:saved)
                }
                guard login.count==2 else { throw PBError.damaged }
                let opened=try UnifiedVaultSession(address:display,user:login[0],access:login[1],password:password,create:create,recovery:recovery)
                if let remember {
                    if remember { try Keychain.save(JSONEncoder().encode(login),account:account) }
                    else { try Keychain.remove(account:account) }
                }
                return opened
            }
            let (file,scope)=try resolve()
            return try UnifiedVaultSession(file:file,scopeURL:scope,password:password,create:create,deviceKey:deviceKey || recovery)
        }.value
    }

}
