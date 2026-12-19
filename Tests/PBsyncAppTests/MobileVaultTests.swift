// 在不启动手机界面的情况下验证 iOS 首页布局、锁屏隐私和独立密码生成器的约束。
import XCTest
import PBsyncCore
@testable import PBsyncApp

final class MobileVaultTests: XCTestCase {
    /// 新建只使用本次选择的目录书签，取消后重新选择同名目录也不能复用旧授权。
    func testCreationUsesSelectedFolderOnly() throws {
        let folder = VaultLocation(display: "/Documents", permission: Data([1]))
        let other = VaultLocation(display: folder.display, permission: Data([2]))
        XCTAssertNil(VaultSave.location(folder: nil, filename: "工作"))
        let target = try XCTUnwrap(VaultSave.location(folder: other, filename: "工作"))
        XCTAssertEqual(target.display, "/Documents/工作.gsync")
        XCTAssertEqual(target.permission, other.permission)
        XCTAssertNotEqual(target.permission, folder.permission)
        XCTAssertEqual(target.child, "工作.gsync")
        XCTAssertNil(VaultSave.location(folder: other, filename: "../工作"))
        XCTAssertNil(VaultSave.location(folder: target, filename: "工作"))
    }

    /// 首次启动和清除失效记录都回到欢迎页。旧文件的检查结果不能让新授权跳过检查。
    func testLandingWaitsOnlyForTheSelectedLocalFile() {
        let local = VaultLocation(display: "/test/work.gsync", permission: Data([1]))
        let renewed = VaultLocation(display: local.display, permission: Data([2]))
        let remote = VaultLocation(display: "https://example.org/dav", permission: nil)
        XCTAssertEqual(MobileVaultDestination(target: nil, verified: nil), .welcome)
        XCTAssertEqual(MobileVaultDestination(target: local, verified: nil), .checking)
        XCTAssertEqual(MobileVaultDestination(target: local, verified: local), .unlock(local))
        XCTAssertEqual(MobileVaultDestination(target: renewed, verified: local), .checking)
        XCTAssertEqual(MobileVaultDestination(target: nil, verified: local), .welcome)
        XCTAssertEqual(MobileVaultDestination(target: remote, verified: nil), .unlock(remote))
    }

    /// 旋转和分屏按窗口宽度切换，辅助字号不被压进三列。
    func testActionsFollowAvailableWidthAndTextSize() {
        for width: CGFloat in [320, 390, 430, 507] {
            XCTAssertFalse(MobileVaultLayout(width: width).usesColumns(scaledMinimum: 580, accessibility: false))
        }
        for width: CGFloat in [667, 768, 1024, 1366] {
            let window = MobileVaultLayout(width: width)
            XCTAssertTrue(window.usesColumns(scaledMinimum: 580, accessibility: false))
            XCTAssertFalse(window.usesColumns(scaledMinimum: 580, accessibility: true))
        }
        XCTAssertFalse(MobileVaultLayout(width: 768).usesColumns(scaledMinimum: 740, accessibility: false))
    }

    /// 位置只显示短名称和来源，不泄露文件路径、用户信息、上层目录和查询参数。
    func testLockScreenLabelsExcludePrivateDetails() {
        let local = MobileVaultLabel(VaultLocation(display: "/private/app/工作.GSYNC", permission: Data()))
        XCTAssertEqual(local.name, "工作")
        XCTAssertEqual(local.source, "本地保险库")
        let opaque = VaultLocation(display: "/private/app/id", permission: Data())
        XCTAssertEqual(MobileVaultLabel(opaque).name, "已选文件")
        let address = "https://user:secret@example.org:8443/private/team/?token=value"
        let remote = MobileVaultLabel(VaultLocation(display: address, permission: nil))
        XCTAssertEqual(remote.name, "team")
        XCTAssertEqual(remote.source, "WebDAV · example.org:8443")
        let root = MobileVaultLabel(VaultLocation(display: "https://example.org/dav/", permission: nil))
        XCTAssertEqual(root.name, "example.org")
        XCTAssertEqual(root.source, "WebDAV")
    }

    /// 文件提供方和原生层的错误均可能携带路径，凭据错误应保留可操作的提示。
    func testLockScreenMessagesDoNotExposeDiagnostics() {
        let diagnostic = "read error /private/app/work.gsync"
        let provider = NSError(domain: "Provider", code: 1, userInfo: [NSLocalizedDescriptionKey: diagnostic])
        let errors: [Error] = [provider, PBError.invalid(diagnostic)]
        for error in errors {
            let message = VaultLandingFeedback.message(for: error)
            XCTAssertFalse(message.isEmpty)
            XCTAssertFalse(message.contains("read error"))
            XCTAssertFalse(message.contains("/private"))
        }
        let guidance = "无法解锁，请核对主密码或恢复密钥。"
        XCTAssertEqual(VaultLandingFeedback.message(for: PBError.invalid(guidance)), guidance)
    }

    /// 覆盖全部非空字符组合及长度边界。断言不打印任何候选密码。
    func testEverySelectedCharacterGroupIsPresentAndNoOthersAreUsed() {
        let groups = VaultPasswordGenerator.CharacterGroup.allCases
        XCTAssertEqual(groups.map(\.characters), [
            "abcdefghijklmnopqrstuvwxyz", "ABCDEFGHIJKLMNOPQRSTUVWXYZ", "0123456789", "!@#$%&*+-_=?.:"
        ])
        for mask in 1..<(1 << groups.count) {
            var options = VaultPasswordGenerator()
            for (index, group) in groups.enumerated() where mask & (1 << index) == 0 {
                options.toggle(group)
            }
            for length in [8, 24, 64] {
                options.setLength(length)
                let password = options.generate()
                XCTAssertEqual(password.count, length)
                let characters = Set(password)
                XCTAssertTrue(characters.isSubset(of: Set(options.groups.flatMap { $0.characters })))
                for (index, group) in groups.enumerated() {
                    XCTAssertEqual(!characters.isDisjoint(with: group.characters), mask & (1 << index) != 0)
                }
            }
        }
    }

    /// 越界长度和取消最后一个字符组都应保持原选项，避免生成器进入无效状态。
    func testGeneratorRejectsInvalidSelections() {
        var options = VaultPasswordGenerator()
        XCTAssertEqual(options.length, 24)
        options.setLength(7)
        options.setLength(65)
        XCTAssertEqual(options.length, 24)
        for group in VaultPasswordGenerator.CharacterGroup.allCases { options.toggle(group) }
        XCTAssertEqual(options.groups, [.symbols])
        options.toggle(.digits)
        XCTAssertEqual(options.groups, [.symbols, .digits])
    }
}
