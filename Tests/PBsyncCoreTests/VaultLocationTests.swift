// 最近位置清理只使用隔离偏好和临时文件，不读取真实 App Group、凭据或保险库。
import XCTest
@testable import PBsyncCore

final class VaultLocationTests: XCTestCase {
    /// 文件名限制按带后缀的 UTF-8 字节计算。路径分隔符和嵌入的控制字符不能进入保存目标。
    func testOutputFilenameBoundaries() {
        let limit = String(repeating: "界", count: 83)
        XCTAssertEqual(VaultLocation.outputFilename(limit), limit + ".gsync")
        XCTAssertNil(VaultLocation.outputFilename(limit + "x"))
        XCTAssertEqual(VaultLocation.outputFilename(" 工作.GsYnC "), "工作.GsYnC")
        XCTAssertEqual(VaultLocation.outputFilename("👩‍💻"), "👩‍💻.gsync")
        for name in ["", ".hidden", "../work", "a\\b", "a:b", "a\nb", "a\0b", "a/\u{301}b"] {
            XCTAssertNil(VaultLocation.outputFilename(name))
        }
    }

    /// 旧记录若包含子路径或缺少后缀，在解析系统书签前拒绝，不能替换上次有效的授权。
    func testStoredChildIsNotRewritten() throws {
        let suite = "VaultLocationTests." + UUID().uuidString
        let defaults = try XCTUnwrap(UserDefaults(suiteName: suite))
        defer { defaults.removePersistentDomain(forName: suite) }
        let original = VaultLocation(display: "/test/ a.GSYNC", permission: Data([1]), child: " a.GSYNC")
        try original.remember(in: defaults)
        XCTAssertEqual(VaultLocation.recent(in: defaults), original)
        for name in ["../other.gsync", "sub/a.gsync", "sub\\a.gsync", "work", "a\0.gsync"] {
            var invalid = original
            invalid.child = name
            XCTAssertThrowsError(try invalid.remember(in: defaults))
            XCTAssertThrowsError(try invalid.resolve()) { error in
                guard case PBError.invalid(_) = error else { return XCTFail("不应进入系统书签解析") }
            }
            XCTAssertEqual(VaultLocation.recent(in: defaults), original)
        }
        var corrupt = original
        corrupt.child = "../other.gsync"
        defaults.set(try JSONEncoder().encode(corrupt), forKey: "vault.recent.v3")
        XCTAssertNil(VaultLocation.recent(in: defaults))
    }

    /// 旧检查迟到时，不能移除新授权、改选的其他文件或 WebDAV 地址。
    @MainActor func testOnlyMatchingLocalRecordIsForgotten() throws {
        let suite = "VaultLocationTests." + UUID().uuidString
        let defaults = try XCTUnwrap(UserDefaults(suiteName: suite))
        defer { defaults.removePersistentDomain(forName: suite) }
        let original = VaultLocation(display: "/test/a.GSYNC", permission: Data([1]), child: "a.GSYNC")
        let renewed = VaultLocation(display: original.display, permission: Data([2]), child: original.child)
        let other = VaultLocation(display: "/test/b.gsync", permission: Data([1]), child: "b.gsync")
        let remote = VaultLocation(display: "https://example.org/dav", permission: nil)
        XCTAssertNil(VaultLocation.recent(in: defaults))
        for current in [renewed, other, remote] {
            try current.remember(in: defaults)
            original.forgetIfRecent(in: defaults)
            remote.forgetIfRecent(in: defaults)
            XCTAssertEqual(VaultLocation.recent(in: defaults), current)
        }
        try original.remember(in: defaults)
        XCTAssertEqual(VaultLocation.recent(in: defaults), original)
        original.forgetIfRecent(in: defaults)
        XCTAssertNil(VaultLocation.recent(in: defaults))
    }

    /// 文件为空仍属于已存在，元数据探测不得创建缺失的文件，也不检查远端连接。
    func testMissingFileProbeDoesNotCreateOrOpenAVault() async throws {
        let file = FileManager.default.temporaryDirectory.appendingPathComponent(UUID().uuidString + ".gsync")
        XCTAssertTrue(VaultLocation.isMissingItem(at: file))
        XCTAssertFalse(FileManager.default.fileExists(atPath: file.path))
        try Data().write(to: file, options: .withoutOverwriting)
        defer { try? FileManager.default.removeItem(at: file) }
        XCTAssertFalse(VaultLocation.isMissingItem(at: file))
        let remote = VaultLocation(display: "https://example.invalid/dav", permission: nil)
        let missing = await remote.isMissingLocalFile()
        XCTAssertFalse(missing)
    }

    /// 只接受明确的文件缺失错误。错误码所属域、授权、网络和原生解锁错误不能混用。
    func testFileAbsenceRequiresAnExplicitSystemError() {
        let missing = NSError(domain: NSCocoaErrorDomain, code: NSFileReadNoSuchFileError)
        XCTAssertTrue(VaultLocation.confirmsAbsence(missing))
        XCTAssertTrue(VaultLocation.confirmsAbsence(NSError(domain: NSCocoaErrorDomain, code: NSFileNoSuchFileError)))
        XCTAssertTrue(VaultLocation.confirmsAbsence(POSIXError(.ENOENT)))
        XCTAssertFalse(VaultLocation.confirmsAbsence(POSIXError(.EACCES)))
        XCTAssertFalse(VaultLocation.confirmsAbsence(URLError(.notConnectedToInternet)))
        XCTAssertFalse(VaultLocation.confirmsAbsence(CocoaError(.fileReadNoPermission)))
        XCTAssertFalse(VaultLocation.confirmsAbsence(PBError.invalid("保险库文件不存在或不完整。")))
        XCTAssertFalse(VaultLocation.confirmsAbsence(NSError(domain: "Provider", code: missing.code,
                                                              userInfo: [NSUnderlyingErrorKey: missing])))
    }
}
