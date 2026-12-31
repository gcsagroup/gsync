// 桌面首页的路由、目录授权和只读 WebDAV 检查。使用合成位置与内存响应，不接触真实钥匙串或服务器。
#if os(macOS)
import XCTest
import PBsyncCore
@testable import PBsyncApp

final class DesktopVaultTests: XCTestCase {
    /// 移动菜单保留目录显示顺序，禁用子孙、失去父级的目录和循环链，正常的同名目录仍可选。
    func testBookmarkMenuUsesLiveFoldersOnly() {
        let root = Item(kind: .folder, title: "资料", order: 1)
        let child = Item(kind: .folder, title: "文章", parentID: root.id, order: 2)
        let sibling = Item(kind: .folder, title: "文章", order: 3)
        let deleted = Item(kind: .folder, title: "已删除")
        let orphan = Item(kind: .folder, title: "孤立", parentID: deleted.id, order: 4)
        var loop = Item(kind: .folder, title: "循环", order: 5)
        loop.parentID = loop.id
        let bookmark = Item(kind: .bookmark, title: "非目录")
        let invalid = Item(kind: .folder, title: "父级不是目录", parentID: bookmark.id, order: 6)
        let rows = [loop, deleted, child, root, sibling, orphan, bookmark, invalid].map {
            Revision(deviceID: UUID(), time: LogicalTime(milliseconds: 1), item: $0, deleted: $0.id == deleted.id)
        }
        let folders = DesktopBookmarkFolders(SpaceState(name: "测试", kind: .bookmarks, revisions: rows))
        XCTAssertEqual(folders.items.map(\.id), [root, child, sibling, orphan, loop, invalid].map(\.id))
        XCTAssertEqual(folders.destination(child, moving: root.id).path, "资料 / 文章")
        XCTAssertFalse(folders.destination(child, moving: root.id).enabled)
        XCTAssertTrue(folders.destination(sibling, moving: root.id).enabled)
        for folder in [orphan, loop, invalid] {
            let target = folders.destination(folder, moving: root.id)
            XCTAssertFalse(target.enabled)
            XCTAssertEqual(target.path, folder.title)
        }
    }

    /// 无记录直接欢迎，已核对的文件直接解锁。远端缺少登录信息时允许从连接页退回欢迎页。
    func testHomeUsesOnlyAvailableLocationsAndCredentials() {
        let local = VaultLocation(display: "/fixture/work.gsync", permission: Data([1]))
        let remote = VaultLocation(display: "https://example.org/dav/", permission: nil)
        guard case .welcome = DesktopVaultPage.home(nil, hasLogin: false, reconnect: true),
              case .unlock(let file) = DesktopVaultPage.home(local, hasLogin: false, reconnect: true),
              case .unlock(let saved) = DesktopVaultPage.home(remote, hasLogin: true, reconnect: true),
              case .connect(let address) = DesktopVaultPage.home(remote, hasLogin: false, reconnect: true),
              case .welcome = DesktopVaultPage.home(remote, hasLogin: false, reconnect: false)
        else { return XCTFail("桌面首页路由不正确") }
        XCTAssertEqual(file.location, local)
        XCTAssertEqual(saved.location, remote)
        XCTAssertEqual(address, remote.display)
    }

    /// 新建仅在用户授权目录内追加单个文件名，保留授权，禁止越界和误用远端位置。
    func testCreateStaysWithinAuthorizedFolder() throws {
        let folder = VaultLocation(display: "/fixture", permission: Data([1]))
        let file = try XCTUnwrap(VaultSave.location(folder: folder, filename: " 工作 "))
        XCTAssertEqual(file.child, "工作.gsync")
        XCTAssertEqual(file.display, "/fixture/工作.gsync")
        XCTAssertEqual(file.permission, folder.permission)
        XCTAssertEqual(VaultSave.location(folder: folder, filename: "Work.GSYNC")?.child, "Work.GSYNC")
        for name in [" ", ".gsync", "..", "../work", "a/b", "a:b", "a\0b", String(repeating: "界", count: 84)] {
            XCTAssertNil(VaultSave.location(folder: folder, filename: name))
        }
        XCTAssertNil(VaultSave.location(folder: file, filename: "child"))
        XCTAssertNil(VaultSave.location(folder: VaultLocation(display: "https://example.org", permission: nil),
                                               filename: "child"))
    }

    /// 凭据只能通过单独的授权头发送，拒绝明文公网、嵌入账号及查询参数。
    func testServerRejectsUnsafeAddresses() throws {
        for address in ["http://example.org/", "https://user@example.org/", "https://example.org/?token=test",
                        "https://example.org/#secret", "file:///private/test", ""] {
            XCTAssertThrowsError(try server(address))
        }
        let local = try server(" http://127.0.0.1:8080/dav/ ")
        XCTAssertEqual(local.location.display, "http://127.0.0.1:8080/dav/")
    }

    /// 清单存在时不读取目录，明确缺失后也只允许深度为一的只读检查。
    func testConnectionChecksManifestBeforeListingAndNeverWrites() async throws {
        let target = try server()
        var methods: [String] = []
        let existing = try await target.inspect { request in
            methods.append(request.httpMethod ?? "")
            XCTAssertEqual(request.url?.path, "/dav/manifest.pbv")
            return (200, Data())
        }
        XCTAssertEqual(existing, .existing)
        XCTAssertEqual(methods, ["GET"])
        methods = []
        let empty = try await target.inspect { request in
            methods.append(request.httpMethod ?? "")
            if request.httpMethod == "GET" { return (404, Data()) }
            XCTAssertEqual(request.value(forHTTPHeaderField: "Depth"), "1")
            return (207, self.listing())
        }
        XCTAssertEqual(empty, .empty)
        XCTAssertEqual(methods, ["GET", "PROPFIND"])
    }

    /// 重定向、认证失败和服务器故障不得被当作清单缺失，失败信息不能包含服务器响应正文。
    func testFailedLookupDoesNotOfferCreation() async throws {
        let target = try server()
        for code in [301, 401, 403, 500] {
            do {
                _ = try await target.inspect { request in
                    XCTAssertEqual(request.httpMethod, "GET")
                    return (code, Data("private response".utf8))
                }
                XCTFail("错误状态不能进入解锁或创建页")
            } catch {
                XCTAssertFalse(VaultLandingFeedback.message(for: error).contains("private response"))
            }
        }
    }

    /// 外来地址、普通文件、子目录、逐项失败和无效 XML 均不能证明目录为空。
    func testOnlyTheRequestedCollectionMayBeEmpty() throws {
        let target = try server()
        XCTAssertNoThrow(try target.checkEmptyDirectory(listing(path: "https://example.org/dav/")))
        for data in [listing(path: "https://other.example/dav/"), listing(path: "/dav/other/"),
                     listing(extra: "<d:response><d:href>/dav/note.txt</d:href></d:response>"),
                     listing(status: 403), Data("<html/>".utf8), Data("<!DOCTYPE x><x/>".utf8)] {
            XCTAssertThrowsError(try target.checkEmptyDirectory(data))
        }
    }

    private func server(_ address: String = "https://example.org/dav") throws -> DesktopVaultServer {
        try DesktopVaultServer(address: address, user: "fixture", access: "test-only", remember: false)
    }

    private func listing(path: String = "/dav/", status: Int = 200, extra: String = "") -> Data {
        Data("""
        <d:multistatus xmlns:d="DAV:">
          <d:response><d:href>\(path)</d:href>
            <d:propstat>
              <d:prop><d:resourcetype><d:collection/></d:resourcetype></d:prop>
              <d:status>HTTP/1.1 \(status) Status</d:status>
            </d:propstat>
          </d:response>\(extra)
        </d:multistatus>
        """.utf8)
    }
}
#endif
