// 最近位置清理只使用隔离偏好和临时文件，不读取真实 App Group、凭据或保险库。
import XCTest
@testable import PBsyncCore

final class VaultLocationTests: XCTestCase {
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
