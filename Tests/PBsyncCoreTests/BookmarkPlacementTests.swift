// 用临时加密库验证收藏移动的事务边界、稀疏顺序和失效的父引用，不访问浏览器。
import Foundation
import XCTest
@testable import PBsyncCore

extension CoreTests {
    /// 放回原位置应保留全部稀疏序号，连磁盘上的密文也不重新生成。
    func testSparsePlacementSkipsWrites() async throws {
        let (store, _) = try await makeStore(temporary(), kind: .bookmarks)
        let a = Item(kind: .folder, title: "一", order: 20)
        let b = Item(kind: .folder, title: "二", order: 40)
        let c = Item(kind: .folder, title: "三", order: 60)
        _ = try await store.importItems([c, b, a])
        let url = await store.fileURL
        let original = try Data(contentsOf: url)
        try await store.placeBookmark(b.id, in: nil, before: c.id)
        try await store.placeBookmark(c.id, in: nil)
        XCTAssertEqual(try Data(contentsOf: url), original)
        try await store.placeBookmark(c.id, in: nil, before: a.id)
        let result = try await store.snapshot()
        XCTAssertEqual(result.items.map(\.id), [c.id, a.id, b.id])
    }

    /// 跨目录移动不能重排第三个目录。过期锚点、循环移动均不留下部分修订。
    func testCrossFolderPlacementAndStaleAnchor() async throws {
        let (store, _) = try await makeStore(temporary(), kind: .bookmarks)
        let a = Item(kind: .folder, title: "来源")
        let b = Item(kind: .folder, title: "目标")
        let other = Item(kind: .folder, title: "其他")
        let moved = Item(kind: .folder, title: "移动", parentID: a.id, order: 5)
        let left = Item(kind: .folder, title: "留下", parentID: a.id, order: 8)
        let anchor = Item(kind: .folder, title: "锚点", parentID: b.id, order: 9)
        let untouched = Item(kind: .folder, title: "旁支", parentID: other.id, order: 42)
        _ = try await store.importItems([a, b, other, moved, left, anchor, untouched])
        let before = try await store.snapshot()
        do {
            try await store.placeBookmark(moved.id, in: b.id, before: left.id)
            XCTFail("不能使用其他目录的锚点")
        } catch PBError.conflict {}
        do {
            try await store.placeBookmark(a.id, in: moved.id)
            XCTFail("不能移到自己的子目录")
        } catch PBError.invalid(_) {}
        let rejected = try await store.snapshot()
        XCTAssertEqual(rejected, before)
        try await store.placeBookmark(moved.id, in: b.id, before: anchor.id)
        let after = try await store.snapshot().current
        XCTAssertEqual(after[moved.id]?.item.parentID, b.id)
        XCTAssertEqual(after[moved.id]?.item.order, 0)
        XCTAssertEqual(after[anchor.id]?.item.order, 1)
        XCTAssertEqual(after[left.id]?.item.order, 0)
        XCTAssertEqual(after[untouched.id], before.current[untouched.id])
    }

    /// 孤立项虽已显示在根目录，显式移回根目录仍必须清除原始父引用。
    func testMovingOrphanToRootRepairsParent() async throws {
        let (store, _) = try await makeStore(temporary(), kind: .bookmarks)
        let orphan = Item(kind: .folder, title: "孤立", parentID: UUID())
        _ = try await store.importItems([orphan])
        try await store.placeBookmark(orphan.id, in: nil)
        let after = try await store.snapshot()
        XCTAssertNil(try XCTUnwrap(after.current[orphan.id]).item.parentID)
    }
}
