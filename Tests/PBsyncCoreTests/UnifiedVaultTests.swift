// 在有 Apple SDK 的机器上从实际 Swift 会话创建、编辑、备份并重开，与 Windows ABI 验收使用相同契约。
import XCTest
@testable import PBsyncCore

final class UnifiedVaultTests: XCTestCase {
    func testLocalAttachmentAndRestore() async throws {
        let dir=FileManager.default.temporaryDirectory.appendingPathComponent(UUID().uuidString,isDirectory:true)
        try FileManager.default.createDirectory(at:dir,withIntermediateDirectories:true)
        defer { try? FileManager.default.removeItem(at:dir) }
        let file=dir.appendingPathComponent("shared.pbsync"), backup=dir.appendingPathComponent("backup.pbsync")
        let session=try UnifiedVaultSession(file:file,scopeURL:dir,password:"swift-fixture",create:true)
        func call(_ op:String,_ request:[String:Any],on vault:UnifiedVaultSession) async throws -> Data {
            try await vault.perform(op,request:JSONSerialization.data(withJSONObject:request))
        }
        let saved=try await call("save",["books":false,"kind":"login","title":"Swift","username":"test","password":"test",
            "url":"https://swift.example.test/"],on:session)
        let row=try JSONDecoder().decode(Revision.self,from:saved)
        let bytes=Data(repeating:81,count:262147), item=row.item.id.uuidString.lowercased()
        let updated=try await call("attach",["books":false,"id":item,"expected":row.id.uuidString.lowercased(),"name":"sample.bin",
            "data":bytes.base64EncodedString()],on:session)
        let attachment=try XCTUnwrap(JSONDecoder().decode(Revision.self,from:updated).item.attachments.first)
        XCTAssertEqual(attachment.chunks?.count,2)
        _=try await call("backup",["path":backup.path,"password":"restore-fixture","replace":false],on:session)
        await session.lock()
        let restored=try UnifiedVaultSession(file:backup,scopeURL:dir,password:"restore-fixture",create:false)
        let result=try await call("attachment",["books":false,"id":item,"attachment":attachment.id.uuidString.lowercased()],on:restored)
        XCTAssertEqual(try JSONDecoder().decode(Data.self,from:result),bytes)
        let passwords=UnifiedFeatureStore(session:restored,bookmarks:false)
        let matches=try await passwords.siteState("https://swift.example.test")
        XCTAssertEqual(matches.items.map(\.id),[row.item.id])
        await restored.lock()
        XCTAssertThrowsError(try UnifiedVaultSession(file:backup,scopeURL:dir,password:"wrong",create:false))
    }
}
