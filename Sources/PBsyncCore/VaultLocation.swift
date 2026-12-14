// 应用与凭据扩展共享授权位置。远端位置仅保存地址，访问密码归系统钥匙串管理。
import Foundation

public struct VaultLocation: Codable, Sendable {
    public var display: String
    public var permission: Data?
    public var child: String?
    public init(display:String,permission:Data?,child:String?=nil){ self.display=display; self.permission=permission; self.child=child }
    public static var recent: Self? {
        let defaults=UserDefaults(suiteName:AppPaths.group) ?? .standard
        guard let data=defaults.data(forKey:"vault.recent.v3"), let location=try? JSONDecoder().decode(Self.self,from:data),
              location.remote || location.display.lowercased().hasSuffix(".gsync") else { return nil }
        return location
    }
    public func remember() throws {
        let defaults=UserDefaults(suiteName:AppPaths.group) ?? .standard
        defaults.set(try JSONEncoder().encode(self),forKey:"vault.recent.v3")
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
    /// 先验证口令并打开会话，再记录用户选择保存的 WebDAV 访问凭据。
    public func open(password:String,create:Bool=false,deviceKey:Bool=false,recovery:Bool=false,user:String="",access:String="",remember:Bool?=nil) async throws -> UnifiedVaultSession {
        try await Task.detached(priority:.userInitiated) {
            guard !(create && (deviceKey || recovery)) else { throw PBError.invalid("新建保险库需要设置主密码。") }
            if remote {
                guard !deviceKey else { throw PBError.unauthorized }
                var login=[user,access]
                let account="vault.webdav."+Crypto.digest(Data(display.utf8))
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
