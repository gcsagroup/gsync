// 桌面配对桥和系统凭据提供器共用业务接口。按站点访问只解密当前来源的账号，保存使用读取时的版本。
import Foundation

public protocol WebsiteStore: Actor {
    func snapshot() async throws -> SpaceState
    func siteState(_ origin:String) async throws -> SpaceState
    func saveWebsiteLogin(origin:String,username:String,password:String,expected:String,automatic:Bool) async throws -> Bool
    func importItems(_ items:[Item],bookmarkBaselines:[String:BrowserBookmarkBaseline]) async throws -> Int
    func delete(_ id:UUID) async throws -> Int
}
extension VaultStore: WebsiteStore {
    public func siteState(_ origin:String) throws -> SpaceState { try snapshot() }
}
public actor UnifiedFeatureStore: WebsiteStore {
    let session:UnifiedVaultSession
    let books:Bool
    let device=UUID()
    public init(session:UnifiedVaultSession,bookmarks:Bool) { self.session=session; books=bookmarks }
    private func call(_ op:String,_ fields:[String:Any]) async throws -> Data {
        var request=fields; request["books"]=books
        return try await session.perform(op,request:JSONSerialization.data(withJSONObject:request))
    }
    public func identity() async throws -> UUID {
        try JSONDecoder().decode(UUID.self,from:try await call("identity",[:]))
    }
    public func snapshot() async throws -> SpaceState { try Coding.decode(SpaceState.self,from:try await call("snapshot",[:])) }
    public func siteState(_ origin:String) async throws -> SpaceState {
        guard !books, CredentialPolicy.origin(origin)==origin else { throw PBError.unauthorized }
        return try Coding.decode(SpaceState.self,from:try await call("snapshot",["origin":origin]))
    }
    private func commit(_ rows:[Revision],_ generation:Int) async throws {
        guard !rows.isEmpty else { return }
        let revisions=try JSONSerialization.jsonObject(with:Coding.encode(rows))
        _=try await call("commit",["generation":generation,"revisions":revisions])
    }
    private func revision(_ item:Item,_ previous:Revision?,deleted:Bool=false) throws -> Revision {
        try item.validate(in:books ? .bookmarks:.vault)
        return Revision(deviceID:device,time:(previous?.time ?? LogicalTime(milliseconds:0)).next(),
                        parents:previous.map { [$0.id] } ?? [],item:item,deleted:deleted)
    }
    public func save(_ item:Item) async throws {
        let snapshot=try await snapshot()
        try await commit([try revision(item,snapshot.current[item.id])],snapshot.generation)
    }
    public func saveWebsiteLogin(origin:String,username:String,password:String,expected:String,automatic:Bool) async throws -> Bool {
        let state=try await siteState(origin)
        let matches=state.items.filter { $0.fields["username"]==username && CredentialPolicy.matches(item:$0,pageURL:origin) }
        guard matches.count<=1, !automatic || matches.count==state.items.count else { throw PBError.conflict }
        let old=matches.first.flatMap { state.current[$0.id] }
        guard (old?.id.uuidString ?? "new")==expected else { throw PBError.conflict }
        if old?.item.fields["password"]==password { return false }
        var item=old?.item ?? Item(kind:.login,title:URL(string:origin)?.host ?? origin,urls:[origin])
        item.fields["username"]=username; item.fields["password"]=password
        try await commit([try revision(item,old)],state.generation); return true
    }
    public func importItems(_ items:[Item],bookmarkBaselines:[String:BrowserBookmarkBaseline]) async throws -> Int {
        guard books, Set(items.map(\.id)).count==items.count else { throw PBError.damaged }
        let state=try await snapshot(), current=state.current
        var changes:[Revision]=[]
        for proposed in items {
            let prior=current[proposed.id]
            let item=prior.flatMap { old in bookmarkBaselines[proposed.id.uuidString.lowercased()]?.applying(proposed,to:old.item) } ?? proposed
            if prior?.deleted==false && prior?.item==item { continue }
            changes.append(try revision(item,prior))
        }
        try await commit(changes,state.generation); return changes.count
    }
    public func delete(_ id:UUID) async throws -> Int {
        let state=try await snapshot(), current=state.current
        guard let prior=current[id],!prior.deleted else { throw PBError.conflict }
        var deleted:Set<UUID>=[id]
        if prior.item.kind == .folder {
            var count=0
            while count != deleted.count {
                count=deleted.count
                for item in state.items where item.parentID.map(deleted.contains)==true { deleted.insert(item.id) }
            }
        }
        let rows=try deleted.compactMap { id in try current[id].map { try revision($0.item,$0,deleted:true) } }
        try await commit(rows,state.generation); return rows.count
    }
}
