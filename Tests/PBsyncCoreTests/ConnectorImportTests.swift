// 只在临时保险库中合并内存生成的连接器结果，不调用来源程序或真实账号。
import Foundation
import XCTest
@testable import PBsyncCore

extension CoreTests {
    private func connectorPreview(_ source: String, ids: [String]) throws -> ImportPreview {
        let rows = ids.map { id -> [String: Any] in
            ["sourceID": id, "title": id, "kind": "login", "urls": ["https://example.invalid"],
             "fields": ["username": id], "notes": "", "tags": [], "attachments": [], "raw": "e30="]
        }
        let package: [String: Any] = ["schema": 1, "source": source, "items": rows, "warnings": []]
        let data = try JSONSerialization.data(withJSONObject: package)
        return try ConnectorImport.parse(data)
    }

    // 同一条目可以来自不同库，但没有库标识或条目标识时不能建立基线。
    func testConnectorIdentityBoundaries() throws {
        for source in ["keepass:", "1password:  ", "other:test"] {
            XCTAssertThrowsError(try connectorPreview(source, ids: ["one"]))
        }
        for ids in [[" "], ["one", "one"], [String(repeating: "é", count: 128)]] {
            XCTAssertThrowsError(try connectorPreview("keepass:test", ids: ids))
        }
        let first = try connectorPreview("1password:team:a", ids: ["one"])
        let second = try connectorPreview("1password:team:b", ids: ["one"])
        XCTAssertNotEqual(first.items.first?.id, second.items.first?.id)
    }

    // 批量预览不落盘，更新按条目继承父修订，输入顺序决定逻辑时钟，重放不增加历史。
    func testConnectorBatchMerge() async throws {
        let (store, _) = try await makeStore(temporary())
        var incoming = try connectorPreview("keepass:test", ids: ["one", "two", "three"])
        let preview = try await store.reconcileSource(incoming, apply: false)
        XCTAssertEqual(preview.imported, 3)
        let empty = try await store.snapshot()
        XCTAssertTrue(empty.revisions.isEmpty)
        _ = try await store.reconcileSource(incoming, apply: true)
        let first = try await store.snapshot()
        incoming.items.reverse()
        for index in incoming.items.indices { incoming.items[index].title += "更新" }
        let update = try await store.reconcileSource(incoming, apply: true)
        XCTAssertEqual(update.imported, 3)
        let replay = try await store.reconcileSource(incoming, apply: true)
        XCTAssertEqual(replay.imported, 0)
        let after = try await store.snapshot()
        XCTAssertEqual(after.revisions.count, 6)
        var clock = try XCTUnwrap(first.revisions.map(\.time).max())
        for item in incoming.items {
            let parent = try XCTUnwrap(first.current[item.id])
            let changed = try XCTUnwrap(after.current[item.id])
            XCTAssertEqual(changed.parents, [parent.id])
            XCTAssertGreaterThan(changed.time, clock)
            XCTAssertEqual(changed.item.order, parent.item.order)
            clock = changed.time
        }
    }

    // 手动修改预览后，尾项身份损坏或内容不符合空间规则都不能留下前半批修订。
    func testInvalidConnectorBatchIsAtomic() async throws {
        let (store, _) = try await makeStore(temporary())
        let valid = try connectorPreview("keepass:test", ids: ["one", "two"])
        var missing = valid
        missing.items[1].sourceData.removeValue(forKey: valid.source)
        var invalid = valid
        invalid.items[1].kind = .bookmark
        for (index, batch) in [missing, invalid].enumerated() {
            do {
                _ = try await store.reconcileSource(batch, apply: true)
                XCTFail("不应接受无效的来源批次")
            } catch PBError.damaged where index == 0 {
                // 无来源原始记录，不能计算可信基线。
            } catch PBError.invalid(_) where index == 1 {
                // 书签不能进入登录保险库。
            }
            let state = try await store.snapshot()
            XCTAssertTrue(state.revisions.isEmpty)
        }
    }
}
