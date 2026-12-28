// 首屏最近位置与解锁会话分开管理。默认配置只保留路径或脱敏地址，主密码不进入偏好设置。
import Foundation
import SwiftUI
import LocalAuthentication
import PBsyncCore
#if os(iOS)
import UIKit
#endif

struct UnifiedRow: Codable, Identifiable, Sendable {
    let id, title, kind, parent, username, url: String
    let order: Int64
}
@MainActor final class UnifiedVaultModel: ObservableObject {
    @Published var recent: VaultLocation?
    @Published var session: UnifiedVaultSession?
    @Published var rows: [UnifiedRow] = [] {
        didSet {
            #if os(iOS)
            listVersion = UUID()
            #endif
        }
    }
    @Published var books = true
    @Published var more = false
    @Published private(set) var landingActivity:String?
    @Published var busy = false
    @Published var trash = false
    @Published var trail: [UnifiedRow] = []
    @Published var message = ""
    @Published private(set) var epoch = UUID()
    #if os(macOS)
    let bridge=AppModel(unifiedOnly:true)
    #else
    let sync = MobileVaultSync()
    let assistant = MobileAssistant()
    @Published private(set) var attachmentPicker = MobileAttachmentPicker()
    private var pendingRefresh = false
    @Published var search = ""
    private(set) var listVersion = UUID()
    private struct BrowseState {
        var trail: [UnifiedRow] = []
        var trash = false
        var query = ""
    }
    private var otherSpace = BrowseState()

    // 两个标签分别记住当前目录、回收站和筛选词。读完才切换，防止旧行在新目录被操作。
    func browseSpace(_ bookmarks: Bool) {
        guard books != bookmarks else { return }
        navigate(books: bookmarks, to: otherSpace)
    }

    func browseDirectory(_ path: [UnifiedRow], trash: Bool = false) {
        navigate(books: books, to: BrowseState(trail: path, trash: trash))
    }

    private func navigate(books target: Bool, to next: BrowseState) {
        let previous = BrowseState(trail: trail, trash: trash, query: search)
        let wasBooks = books, token = epoch
        run { [self] in
            guard token == epoch else { return }
            try await load(books: target, trash: next.trash, parent: next.trail.last?.id ?? "")
            guard token == epoch else { return }
            if wasBooks != target { otherSpace = previous }
            books = target
            trail = next.trail
            trash = next.trash
            search = next.query
        }
    }

    /// 同步下载只刷新列表。选择文件期间暂缓刷新，避免占用导入回调所需的交互任务。
    func refreshImported() {
        guard session != nil else { return }
        if busy || attachmentPicker.id != nil { pendingRefresh = true; return }
        let token = epoch
        busy = true
        Task {
            defer { finish(token) }
            do { try await load() }
            catch { if epoch == token { report(error) } }
        }
    }

    /// 仅允许当前解锁会话中的附件按钮发起，读取下载内容或普通文件操作期间不放宽后台锁定。
    func beginAttachmentPicker(epoch source: UUID) -> UUID? {
        guard source == epoch, session != nil, !busy, UIApplication.shared.isProtectedDataAvailable,
              let ticket = attachmentPicker.begin(epoch: source) else { return nil }
        touch()
        return ticket
    }

    /// 未发起附件操作时一律执行原后台锁定。系统恢复执行时先检查受保护数据和包含休眠的期限。
    func checkAttachmentPicker(background: Bool) {
        if !background && attachmentPicker.id == nil { return }
        guard session != nil, attachmentPicker.allowsReturn(epoch: epoch,
                protectedDataAvailable: UIApplication.shared.isProtectedDataAvailable) else {
            lock()
            return
        }
    }

    /// 先消费本次请求，再将选择交给原页面。导入优先于等待中的同步刷新，旧回调不干扰新会话。
    func finishAttachmentPicker(_ ticket: UUID, perform: () -> Void) {
        let outcome = attachmentPicker.finish(ticket, epoch: epoch,
            protectedDataAvailable: UIApplication.shared.isProtectedDataAvailable)
        switch outcome {
        case .stale: return
        case .locked: lock()
        case .accepted:
            guard session != nil else { return }
            // 系统若在应用仍留在后台时关闭面板，后续不会再发送进入后台事件，须在此恢复普通锁定。
            guard UIApplication.shared.applicationState != .background else {
                lock()
                return
            }
            touch()
            perform()
            if !busy && pendingRefresh { pendingRefresh = false; refreshImported() }
        }
    }
    #endif
    private var lastActivity=Date()
    func touch() { lastActivity=Date() }
    func checkIdle() { if session != nil && Date().timeIntervalSince(lastActivity)>300 { lock() } }
    init() { recent=VaultLocation.recent }
    func lock() {
        epoch=UUID()
        #if os(macOS)
        if let pending=bridge.pendingCredential { bridge.finishCredentialApproval(pending.id,accepted:false) }
        bridge.advanceUnifiedSessions(); bridge.fillPermit=nil; bridge.unifiedStores=[:]; bridge.states=[:]; bridge.entries=[]
        bridge.clearClipboard()
        #endif
        #if os(iOS)
        attachmentPicker = MobileAttachmentPicker()
        sync.stop()
        assistant.stop()
        otherSpace = BrowseState()
        search = ""
        pendingRefresh = false
        #endif
        let previous=session
        landingActivity=nil; session=nil; rows=[]; trail=[]; more=false; busy=false; message=""
        Task { await previous?.lock() }
    }
    private func finish(_ token: UUID) {
        guard token == epoch else { return }
        landingActivity = nil; busy = false
        #if os(iOS)
        if pendingRefresh { pendingRefresh = false; refreshImported() }
        #endif
    }

    func run(landingActivity label:String?=nil, _ action: @escaping () async throws -> Void) {
        guard !busy else { return }
        touch(); busy=true; landingActivity = session == nil ? label:nil
        if landingActivity == nil { message="" }
        let token=epoch
        Task {
            defer { finish(token) }
            do { try await action() } catch { if epoch==token { report(error) } }
        }
    }
    /// 两端锁屏和系统文件选择器共用提示策略，不直接透传文件提供方或原生异常。
    func report(_ error: Error) {
        guard session != nil else { message = VaultLandingFeedback.message(for: error); return }
        #if os(iOS)
        message = MobileVaultFeedback.message(for: error)
        #else
        message = error.localizedDescription
        #endif
    }

    /// 调用方已验证文件缺失。仅同步当前记录，临时选中的文件失效不会清除上一个成功解锁的位置。
    func forgetMissingLocation(_ location: VaultLocation) {
        message = ""
        guard recent == location else { return }
        location.forgetIfRecent()
        recent = VaultLocation.recent
    }

    @discardableResult func open(_ location: VaultLocation, password: String, create: Bool, deviceKey: Bool=false, recovery: Bool=false, user: String="", access: String="", remember: Bool?=nil) async throws -> String? {
        guard !password.isEmpty else { throw PBError.invalid("请输入主密码。") }
        let token=epoch
        let opened=try await location.open(password:password,create:create,deviceKey:deviceKey,recovery:recovery,user:user,access:access,remember:remember)
        guard token==epoch else { await opened.lock(); throw PBError.locked }
        do {
            let request=try JSONSerialization.data(withJSONObject:["books":true,"trash":false,"parent":""] as [String:Any])
            let first=try JSONDecoder().decode(DirectoryPage.self,from:try await opened.perform("directory",request:request))
            #if os(macOS)
            let passwords=UnifiedFeatureStore(session:opened,bookmarks:false), identity=try await passwords.identity()
            let bookmarkID=Coding.stableID("unified-bookmarks-"+identity.uuidString.lowercased())
            #endif
            #if os(iOS)
            let assistantID = try await UnifiedFeatureStore(session: opened, bookmarks: true).identity()
            var syncIdentity: String?
            if !location.remote {
                let value = try await opened.perform("syncIdentity", request: Data("{}".utf8))
                syncIdentity = try JSONDecoder().decode(String.self, from: value)
            }
            #endif
            let recoveryKey = create ? try await opened.recoveryKey():nil
            // 首批内容准备好再发布会话。后台锁定或读取失败时关闭本次句柄，保留原最近位置。
            guard token==epoch else { throw PBError.locked }
            try location.remember()
            #if os(macOS)
            bridge.unifiedStores=[bookmarkID:UnifiedFeatureStore(session:opened,bookmarks:true),identity:passwords]
            bridge.entries=[CatalogEntry(id:bookmarkID,filename:"",kind:.bookmarks),CatalogEntry(id:identity,filename:"",kind:.vault)]
            bridge.states=[bookmarkID:SpaceState(name:"收藏夹",kind:.bookmarks),identity:SpaceState(name:"密码库",kind:.vault)]
            #endif
            touch(); recent=location; books=true; trash=false; trail=[]; message=""
            let old = session
            display(first); session=opened
            #if os(iOS)
            search = ""
            otherSpace = BrowseState()
            assistant.start(self, location: location, identity: assistantID)
            if let syncIdentity { sync.start(self, location: location, identity: syncIdentity) }
            else { sync.stop() }
            #endif
            if let old { Task { await old.lock() } }
            return recoveryKey
        } catch {
            await opened.lock()
            throw error
        }
    }
    /// 已有库重新验证主密码；锁定时丢弃过期任务返回的恢复材料。
    func requestRecoveryKey(password:String) async throws -> String {
        guard let session else { throw PBError.locked }
        let token=epoch, key=try await session.recoveryKey(verifying:password)
        guard epoch==token else { throw PBError.locked }
        return key
    }
    func call(_ op:String,_ fields:[String:Any]) async throws -> Data {
        guard let session else { throw PBError.locked }
        let token=epoch, request=try JSONSerialization.data(withJSONObject:fields)
        let data=try await session.perform(op,request:request)
        guard token==epoch else { throw PBError.locked }
        #if os(iOS)
        if ["save","attach","removeAttachment","delete","recover","commit","classify"].contains(op) { sync.edited() }
        #endif
        return data
    }
    /// 单次保存只发布一条修订。附件正文逐件送往当前句柄，不在内存中拼接整批文件的 Base64。
    func saveEntry(_ value: VaultEditor) async throws {
        var request: [String: Any] = ["id": value.item, "expected": value.version, "books": books, "kind": value.kind,
            "parent": value.parent, "title": value.title, "url": value.url, "username": value.username,
            "password": value.password, "notes": value.notes]
        guard !value.newFiles.isEmpty else {
            _ = try await call("save", request)
            return
        }
        guard !books, value.kind == "login", value.item.isEmpty, value.newFiles.count <= 100 else { throw PBError.conflict }
        let token = epoch
        do {
            for (index, pending) in value.newFiles.enumerated() {
                guard pending.epoch == epoch else { throw PBError.locked }
                let data = try await pending.bytes()
                guard token == epoch else { throw PBError.locked }
                _ = try await call("prepareLoginFile", ["index": index, "name": pending.file.name,
                                                        "data": data.base64EncodedString()])
            }
            request["newFiles"] = value.newFiles.map { ["name": $0.file.name, "digest": $0.digest] }
            _ = try await call("save", request)
        } catch {
            // 读下一件文件失败时丢弃已准备的清单。锁定已销毁原句柄，不触碰新会话。
            if token == epoch { _ = try? await call("clearLoginFiles", [:]) }
            throw error
        }
    }

    /// 设备解锁材料由系统保护，按所选路径隔离，授权文件只保存在应用私有目录。
    func deviceBinding(_ location:VaultLocation) throws -> URL {
        guard !location.remote else { throw PBError.unauthorized }
        return try AppPaths.root().appendingPathComponent("vault-"+Crypto.digest(Data(location.display.utf8)))
    }
    func useBiometrics(_ location:VaultLocation, enabling:Bool) async throws {
        let token=epoch, file=try deviceBinding(location), context=LAContext()
        defer { context.invalidate() }
        try BiometricUnlock.checkAvailability()
        try await BiometricUnlock.authenticate(context:context,reason:enabling ? "为保险库启用生物识别":"解锁保险库")
        guard epoch==token else { throw PBError.locked }
        if enabling {
            let result=try await call("deviceKey",[:])
            var key=try JSONDecoder().decode(Data.self,from:result)
            defer { key.resetBytes(in:0..<key.count) }
            try BiometricUnlock.save(key,file:file,context:context)
        } else if var key=try BiometricUnlock.read(file,context:context) {
            defer { key.resetBytes(in:0..<key.count) }
            try await open(location,password:key.base64EncodedString(),create:false,deviceKey:true)
        }
    }
    private struct DirectoryPage:Decodable { let rows:[UnifiedRow]; let generation:Int64; let continuing:Bool }
    private var directoryGeneration:Int64 = -1
    private func display(_ page:DirectoryPage) {
        directoryGeneration=page.generation
        more=page.rows.count>64
        let visible=Array(page.rows.prefix(64))
        rows=page.continuing ? rows+visible:visible
    }
    func load(append:Bool=false) async throws {
        try await load(books: books, trash: trash, parent: trail.last?.id ?? "", append: append)
    }

    private func load(books: Bool, trash: Bool, parent: String, append: Bool = false) async throws {
        var fields:[String:Any]=["books":books,"trash":trash,"parent":parent]
        if books && !trash {
            if append, let last=rows.last {
                fields["generation"]=directoryGeneration; fields["order"]=last.order; fields["after"]=last.id
            }
            let data=try await call("directory",fields)
            let page=try JSONDecoder().decode(DirectoryPage.self,from:data)
            display(page)
        } else {
            rows=try JSONDecoder().decode([UnifiedRow].self,from:try await call("list",fields))
            more=false; directoryGeneration = -1
        }
    }
}
