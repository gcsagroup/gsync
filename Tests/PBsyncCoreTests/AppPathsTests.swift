// 以独立临时配置验证首次启动和恢复失败边界，不访问实际共享容器。
import Foundation
import XCTest
@testable import PBsyncCore

final class AppPathsTests: XCTestCase {
    private func temporaryRoot() -> URL {
        FileManager.default.temporaryDirectory.appendingPathComponent(UUID().uuidString, isDirectory: true)
    }

    // 只在文件缺失时生成身份。损坏、空文件和非 UUID 内容不得触发自动重建。
    func testDeviceIdentityIsStableAndDamageIsPreserved() throws {
        let root = temporaryRoot()
        defer { try? FileManager.default.removeItem(at: root) }
        let id = try AppPaths.deviceID(at: root)
        XCTAssertEqual(try AppPaths.deviceID(at: root), id)
        let path = root.appendingPathComponent("device-id")
        for bytes in [Data(), Data(repeating: 65, count: 36), Data(repeating: 0xff, count: 2048)] {
            try SafeFile.write(bytes, to: path)
            XCTAssertThrowsError(try AppPaths.deviceID(at: root))
            XCTAssertEqual(try Data(contentsOf: path), bytes)
        }
    }

    // 非法新增与重复身份都不能使原本可读的清单失效。
    func testRejectedEntryDoesNotChangeCatalog() throws {
        let root = temporaryRoot()
        defer { try? FileManager.default.removeItem(at: root) }
        XCTAssertTrue(try Catalog.read(at: root).isEmpty)
        let id = UUID()
        let entry = CatalogEntry(id: id, filename: id.uuidString.lowercased() + ".gsync", kind: .vault)
        try Catalog.add(entry, at: root)
        let invalid = CatalogEntry(id: UUID(), filename: "../outside.gsync", kind: .bookmarks)
        XCTAssertThrowsError(try Catalog.add(invalid, at: root))
        XCTAssertThrowsError(try Catalog.add(entry, at: root))
        XCTAssertEqual(try Catalog.read(at: root).map(\.id), [id])
    }

    // 指向缺失目标的链接本身已存在，不能被识别为尚未初始化的路径。
    func testDanglingLinksAreNotReplaced() throws {
        let root = temporaryRoot()
        defer { try? FileManager.default.removeItem(at: root) }
        try SafeFile.privateDirectory(root)
        let manager = FileManager.default
        for name in ["device-id", "catalog.json"] {
            try manager.createSymbolicLink(atPath: root.appendingPathComponent(name).path, withDestinationPath: "missing")
        }
        XCTAssertThrowsError(try AppPaths.deviceID(at: root))
        XCTAssertThrowsError(try Catalog.read(at: root))
        XCTAssertEqual(try manager.destinationOfSymbolicLink(atPath: root.appendingPathComponent("device-id").path), "missing")
    }
}
