// 从内存修订核对 Apple 列表的搜索范围、回收站、异常父链及顺序，不打开真实保险库。
import Foundation
import XCTest
import PBsyncCore
@testable import PBsyncApp

final class LibraryItemsTests: XCTestCase {
    private func revision(_ item: Item, time: Int64 = 1, deleted: Bool = false) -> Revision {
        Revision(deviceID: UUID(), time: LogicalTime(milliseconds: time), item: item, deleted: deleted)
    }

    // 被删除或改名的历史版本不能在搜索中复活，搜索不受当前目录限制。
    func testLatestRevisionAndSearch() {
        let folder = Item(kind: .folder, title: "资料")
        let old = Item(kind: .bookmark, title: "旧名称", parentID: folder.id)
        let new = Item(id: old.id, kind: .bookmark, title: "新名称", parentID: folder.id,
                       urls: ["https://example.org", "https://second.example"])
        let removed = Item(kind: .bookmark, title: "已删除", parentID: folder.id)
        let state = SpaceState(name: "测试", kind: .bookmarks, revisions: [
            revision(new, time: 2), revision(old), revision(folder), revision(removed),
            revision(removed, time: 3, deleted: true)
        ])
        XCTAssertEqual(state.libraryItems(search: "", showDeleted: false, folder: folder.id), [new])
        XCTAssertEqual(state.libraryItems(search: "SECOND", showDeleted: false, folder: nil), [new])
        XCTAssertTrue(state.libraryItems(search: "旧名称", showDeleted: false, folder: nil).isEmpty)
        XCTAssertEqual(state.libraryItems(search: "删除", showDeleted: true, folder: UUID()), [removed])
    }

    // 缺失父级与循环父链下的兄弟项归根，不能被失效的目录筛选选中。
    func testInvalidParentsFallBackToRoot() {
        let a = UUID(), b = UUID()
        let items = [
            Item(id: a, kind: .folder, title: "甲", parentID: b),
            Item(id: b, kind: .folder, title: "乙", parentID: a),
            Item(kind: .bookmark, title: "子项一", parentID: a),
            Item(kind: .bookmark, title: "子项二", parentID: a),
            Item(kind: .bookmark, title: "孤立项", parentID: UUID())
        ]
        let state = SpaceState(name: "测试", kind: .bookmarks, revisions: items.map { revision($0) })
        let root = state.libraryItems(search: "", showDeleted: false, folder: nil)
        XCTAssertEqual(root, items.sorted { $0.id.uuidString < $1.id.uuidString })
        XCTAssertTrue(state.libraryItems(search: "", showDeleted: false, folder: a).isEmpty)
    }

    // 密码库只匹配允许展示的字段，同名同序的回收站条目按身份稳定排列。
    func testVaultSearchAndTieBreak() {
        let first = Item(kind: .login, title: "账号", fields: ["username": "Alice", "password": "hidden"], notes: "hidden")
        let second = Item(kind: .login, title: "账号")
        let state = SpaceState(name: "测试", kind: .vault, revisions: [
            revision(second, deleted: true), revision(first, deleted: true)
        ])
        XCTAssertEqual(state.libraryItems(search: "alice", showDeleted: true, folder: nil), [first])
        XCTAssertTrue(state.libraryItems(search: "hidden", showDeleted: true, folder: nil).isEmpty)
        let expected = [first, second].sorted { $0.id.uuidString < $1.id.uuidString }
        XCTAssertEqual(state.libraryItems(search: "", showDeleted: true, folder: nil), expected)
    }
}
