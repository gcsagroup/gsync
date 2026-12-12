import XCTest
import PBsyncCore
@testable import PBsyncApp

final class UnifiedEditingTests: XCTestCase {
    func testRenameAndAttachPreserveBookmarkMetadataAndAllURLs() async throws {
        let dir = FileManager.default.temporaryDirectory.appendingPathComponent(UUID().uuidString)
        try FileManager.default.createDirectory(at: dir, withIntermediateDirectories: true)
        defer { try? FileManager.default.removeItem(at: dir) }
        let vault = try UnifiedVaultSession(file: dir.appendingPathComponent("test.pbsync"), scopeURL: dir,
                                            password: "local-test-password", create: true)
        let store = UnifiedFeatureStore(session: vault, bookmarks: true)
        func call(_ op: String, _ fields: [String: Any]) async throws -> Data {
            try await vault.perform(op, request: JSONSerialization.data(withJSONObject: fields))
        }

        // 先建书签，再模拟另一端更新；编辑器只能以最新详情填表。
        for urls in [[], ["https://example.org/new", "https://example.org/second"]] {
            let metadata = #"{"status":"pending","reason":"待补读"}"#
            var item = Item(kind: .bookmark, title: "列表中的旧标题", urls: ["https://example.org/old"])
            try await store.save(item)
            item.title = "另一端的新标题"
            item.urls = urls
            item.fields["bookmarkAI"] = metadata
            try await store.save(item)
            let id = item.id.uuidString.lowercased()
            let detail = try await call("detail", ["id": id, "books": true])
            let draft = try VaultEditor(revision: detail)
            XCTAssertEqual(draft.title, item.title)
            XCTAssertEqual(draft.url, urls.first ?? "")
            let edited = try await call("save", ["books": true, "id": id, "expected": draft.version,
                                                   "title": "只改标题", "url": draft.url])
            let afterEdit = try JSONDecoder().decode(Revision.self, from: edited)
            XCTAssertEqual(afterEdit.item.urls, urls)
            XCTAssertEqual(afterEdit.item.fields["bookmarkAI"], metadata)

            let attached = try await call("attach", ["books": true, "id": id, "expected": afterEdit.id.uuidString.lowercased(),
                                                      "name": "说明.txt", "data": Data("附件".utf8).base64EncodedString()])
            let afterAttach = try JSONDecoder().decode(Revision.self, from: attached)
            XCTAssertEqual(afterAttach.item.urls, urls)
            XCTAssertEqual(afterAttach.item.fields["bookmarkAI"], metadata)
            XCTAssertEqual(afterAttach.item.attachments.first?.name, "说明.txt")
        }
        await vault.lock()
    }
}
