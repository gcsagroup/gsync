// 在不启动手机界面的情况下验证 iOS 首页布局、附件、编辑草稿、锁屏隐私和独立密码生成器的约束。
import XCTest
import PBsyncCore
@testable import PBsyncApp

final class MobileVaultTests: XCTestCase {
    /// 选择和取消共用一次性请求。普通进入后台、已结束的操作和过期回调都不能继续保留会话。
    func testAttachmentPickerPreservesOnlyTheCurrentRequest() throws {
        var picker = MobileAttachmentPicker()
        let epoch = UUID()
        let now = ContinuousClock.now
        XCTAssertFalse(picker.allowsReturn(epoch: epoch, protectedDataAvailable: true, now: now))
        let first = try XCTUnwrap(picker.begin(epoch: epoch, now: now))
        let later = now.advanced(by: .seconds(299))
        XCTAssertNil(picker.begin(epoch: epoch, now: later))
        XCTAssertTrue(picker.allowsReturn(epoch: epoch, protectedDataAvailable: true, now: later))
        XCTAssertEqual(picker.finish(first, epoch: epoch, protectedDataAvailable: true, now: later), .accepted)
        XCTAssertFalse(picker.allowsReturn(epoch: epoch, protectedDataAvailable: true, now: later))

        let second = try XCTUnwrap(picker.begin(epoch: epoch, now: later))
        XCTAssertEqual(picker.finish(first, epoch: epoch, protectedDataAvailable: true, now: later), .stale)
        XCTAssertEqual(picker.id, second)
        XCTAssertEqual(picker.finish(second, epoch: epoch, protectedDataAvailable: true, now: later), .accepted)
        XCTAssertNil(picker.deadline)
    }

    /// 模拟系统挂起期间跨过五分钟、锁屏或会话失效。即使没有收到定时回调，也要拒绝文件结果。
    func testAttachmentPickerRejectsUnsafeReturn() throws {
        let epoch = UUID()
        let now = ContinuousClock.now
        for (source, available, elapsed) in [(epoch, true, 300), (epoch, false, 1), (UUID(), true, 1)] {
            var picker = MobileAttachmentPicker()
            let ticket = try XCTUnwrap(picker.begin(epoch: epoch, now: now))
            let returned = now.advanced(by: .seconds(elapsed))
            XCTAssertFalse(picker.allowsReturn(epoch: source, protectedDataAvailable: available, now: returned))
            XCTAssertEqual(picker.finish(ticket, epoch: source, protectedDataAvailable: available, now: returned), .locked)
            XCTAssertNil(picker.id)
            XCTAssertEqual(picker.finish(ticket, epoch: epoch, protectedDataAvailable: true, now: returned), .stale)
        }
    }

    /// 只隐藏最后一个扩展名。下载保留原名，隐藏文件、无后缀名称和仅有空白的前缀不能被截空。
    func testAttachmentDisplayName() {
        let file = MobileAttachmentFile(id: "a", name: "行程.v2.PDF", remoteSize: nil)
        XCTAssertEqual(file.displayName, "行程.v2")
        XCTAssertEqual(file.downloadName, "行程.v2.PDF")
        XCTAssertEqual(file.kind, .pdf)
        for name in [".env", "说明", "名称.", "目录.v2/说明", " .txt"] {
            XCTAssertEqual(MobileAttachmentFile(id: "b", name: name, remoteSize: nil).displayName, name)
        }
    }

    /// 同名附件分别保留，读取和删除定位到原修订下的 ID，新增时不传替换目标。
    func testAttachmentActionsUseRevisionAndFileID() throws {
        let target = MobileAttachmentTarget(item: "item", books: true, epoch: UUID())
        let response = Data(#"""
        {"id":"v2","deleted":false,"item":{"id":"item","attachments":[
          {"id":"first","name":"记录.TXT"},
          {"id":"second","name":"记录.TXT","remoteSize":3}
        ]}}
        """#.utf8)
        let snapshot = try MobileAttachmentSnapshot(response: response, target: target)
        XCTAssertEqual(snapshot.files.map(\.id), ["first", "second"])
        XCTAssertNil(snapshot.files.first?.remoteSize)
        let second = snapshot.selection(try XCTUnwrap(snapshot.files.last))
        XCTAssertEqual(second.target, target)
        XCTAssertEqual(second.file.kind, .text)
        XCTAssertEqual(second.file.badge, "TXT")
        XCTAssertEqual(second.request["attachment"] as? String, "second")
        XCTAssertEqual(second.request["id"] as? String, target.item)
        XCTAssertEqual(second.request["books"] as? Bool, true)
        XCTAssertEqual(second.request["expected"] as? String, "v2")
        let add = try snapshot.addRequest(name: second.file.name, data: Data([0, 1, 2]))
        XCTAssertNil(add["attachment"])
        XCTAssertEqual(add["expected"] as? String, "v2")
        XCTAssertEqual(add["data"] as? String, "AAEC")
        XCTAssertThrowsError(try snapshot.addRequest(name: "超限", data: Data(count: MobileAttachmentData.limit + 1)))
        XCTAssertThrowsError(try snapshot.addRequest(name: String(repeating: "字", count: 342), data: Data()))
    }

    /// 跨条目、已删除或损坏的清单不能驱动旧页面执行写操作。
    func testAttachmentRejectsStaleOrAmbiguousSnapshot() throws {
        let target = MobileAttachmentTarget(item: "item", books: false, epoch: UUID())
        func read(id: String = "item", deleted: Bool = false, files: [[String: Any]] = []) throws {
            let item: [String: Any] = ["id": id, "attachments": files]
            let data = try JSONSerialization.data(withJSONObject: ["id": "v1", "deleted": deleted, "item": item] as [String: Any])
            _ = try MobileAttachmentSnapshot(response: data, target: target)
        }
        try read()
        XCTAssertThrowsError(try read(id: "other")) { XCTAssertEqual($0 as? PBError, .conflict) }
        XCTAssertThrowsError(try read(deleted: true)) { XCTAssertEqual($0 as? PBError, .conflict) }
        let file = ["id": "same", "name": "附件.txt"]
        XCTAssertThrowsError(try read(files: [file, file])) { XCTAssertEqual($0 as? PBError, .damaged) }
        XCTAssertThrowsError(try read(files: [["id": "one", "name": "附件.txt", "remoteSize": -1]]))
        XCTAssertThrowsError(try read(files: [["id": "one", "name": ""]]))
        let full: [[String: Any]] = (0..<100).map { ["id": String($0), "name": "同名.txt"] }
        try read(files: full)
        XCTAssertThrowsError(try read(files: full + [["id": "extra", "name": "同名.txt"]]))
    }

    /// 未知文件只提供安全的保存名。二进制要按桥接返回的 Base64 原样解码，拒绝损坏的回执。
    func testAttachmentDownloadNamesAndBytes() async throws {
        let file = MobileAttachmentFile(id: "a", name: "../目录\\压缩:包.ZIP", remoteSize: nil)
        XCTAssertNil(file.kind)
        XCTAssertEqual(file.badge, "ZIP")
        XCTAssertEqual(file.downloadName, "压缩_包.ZIP")
        XCTAssertEqual(MobileAttachmentFile(id: "b", name: "..", remoteSize: nil).downloadName, "附件")
        XCTAssertEqual(MobileAttachmentFile(id: "c", name: "记录.a?b", remoteSize: nil).badge, "FILE")
        let raw = Data([0, 1, 2, 255])
        let response = try JSONEncoder().encode(raw)
        let decoded = try await MobileAttachmentData.decode(response, expectedSize: raw.count)
        XCTAssertEqual(decoded, raw)
        // Base64 本身合法也不能把长度不符的响应交给预览或保存框。
        do {
            _ = try await MobileAttachmentData.decode(response, expectedSize: raw.count + 1)
            XCTFail("附件字节数与修订不一致")
        } catch PBError.damaged {}
        do {
            _ = try await MobileAttachmentData.decode(Data(#""%%%""#.utf8), expectedSize: 0)
            XCTFail("损坏的 Base64 不能当成空文件下载")
        } catch is DecodingError {}
    }

    /// 同名文件可分别移除，只有附件时也应提示放弃。读取来源变化后必须拒绝提交。
    func testNewAccountFilesStayInDraft() async throws {
        let url = FileManager.default.temporaryDirectory.appendingPathComponent(UUID().uuidString + ".txt")
        defer { try? FileManager.default.removeItem(at: url) }
        try Data("first".utf8).write(to: url, options: .withoutOverwriting)
        let epoch = UUID()
        let first = try await MobileDraftFile(url: url, epoch: epoch)
        let second = try await MobileDraftFile(url: url, epoch: epoch)
        XCTAssertNotEqual(first.file.id, second.file.id)
        let original = VaultEditor()
        var draft = original
        draft.newFiles = [first, second]
        draft.newFiles.removeAll { $0.file.id == first.file.id }
        XCTAssertTrue(draft.hasChanges(from: original))
        XCTAssertEqual(draft.newFiles, [second])
        let data = try await second.bytes()
        XCTAssertEqual(data, Data("first".utf8))
        try Data("other".utf8).write(to: url)
        do {
            _ = try await second.bytes()
            XCTFail("不能保存已改变的附件")
        } catch let error as PBError {
            XCTAssertEqual(MobileVaultFeedback.message(for: error), "附件内容已变化，请移除后重新选择。")
        }
        draft.newFiles.removeAll()
        XCTAssertFalse(draft.hasChanges(from: original))
    }

    /// 文件大小恰好达到上限时仍可导入，读到额外一个字节后必须终止，不能静默截断。
    func testAttachmentImportLimit() async throws {
        let file = FileManager.default.temporaryDirectory.appendingPathComponent(UUID().uuidString)
        defer { try? FileManager.default.removeItem(at: file) }
        let bytes = Data(repeating: 7, count: MobileAttachmentData.limit)
        try bytes.write(to: file, options: .withoutOverwriting)
        let loaded = try await MobileAttachmentData.read(file)
        XCTAssertEqual(loaded, bytes)
        try (bytes + Data([8])).write(to: file)
        do {
            _ = try await MobileAttachmentData.read(file)
            XCTFail("不应接受超过 10 MiB 的文件")
        } catch let error as PBError {
            XCTAssertEqual(error, .invalid("每个附件不能超过 10 MB。"))
        }
    }

    /// 扩展名只选择预览器，文本解码要保留换行、移除编码标记并拒绝二进制数据。
    func testAttachmentPreviewFormatsAndText() throws {
        XCTAssertEqual(MobileAttachmentKind(name: "照片.JpEg"), .image)
        XCTAssertEqual(MobileAttachmentKind(name: "行程.周末.PDF"), .pdf)
        XCTAssertEqual(MobileAttachmentKind(name: "备注.txt"), .text)
        XCTAssertNil(MobileAttachmentKind(name: "照片.png.zip"))
        let text = "周末行程\n\n第二行 🌿"
        XCTAssertEqual(try MobileAttachmentKind.decodeText(Data(("\u{feff}" + text).utf8)), text)
        XCTAssertEqual(try MobileAttachmentKind.decodeText(XCTUnwrap(text.data(using: .utf16))), text)
        XCTAssertEqual(try MobileAttachmentKind.decodeText(Data()), "")
        XCTAssertThrowsError(try MobileAttachmentKind.decodeText(Data([1, 0, 2])))
        XCTAssertThrowsError(try MobileAttachmentKind.decodeText(Data([0xff])))
    }

    /// 新建、修改和还原内容的退出行为一致。对密码保留不同 Unicode 编码形式的差异。
    func testEditorDiscardOnlyForChangedFields() {
        let empty = VaultEditor(parent: "folder")
        var added = empty
        XCTAssertFalse(added.hasChanges(from: empty))
        added.parent = ""
        XCTAssertTrue(added.hasChanges(from: empty))
        let initial = VaultEditor(title: "示例", password: "é")
        var draft = initial
        // 附件单独提交后只更新保存版本，不能引发放弃提示，也不能清除已有的字段改动。
        draft.version = "after-attachment"
        XCTAssertFalse(draft.hasChanges(from: initial))
        draft.notes = "尚未保存"
        draft.version = "after-removal"
        XCTAssertTrue(draft.hasChanges(from: initial))
        draft.notes = ""
        XCTAssertFalse(draft.hasChanges(from: initial))
        draft.password = "e\u{301}"
        XCTAssertTrue(draft.hasChanges(from: initial))
    }

    /// 跨目录搜索使用摘要字段，包含首批分页之外的内容。清空查询后由当前目录重新展示。
    func testMobileLibraryMatchesAcrossPages() async throws {
        var rows = (0..<70).map { offset in
            UnifiedRow(id: String(offset), title: "条目 \(offset)", kind: "bookmark", parent: "A",
                       username: "", url: "https://example.test/item/\(offset)", order: Int64(offset))
        }
        rows.append(UnifiedRow(id: "other", title: "邮箱", kind: "login", parent: "",
                               username: "Alice", url: "", order: 71))
        let index = try await MobileLibraryIndex.load(JSONEncoder().encode(rows))
        for (query, expected) in [("  ITEM/69 ", "69"), ("条目 67", "67"), ("alice", "other")] {
            let matches = try await index.matches(query)
            XCTAssertEqual(matches.map(\.id), [expected])
        }
        let blank = try await index.matches(" ")
        XCTAssertTrue(blank.isEmpty)
        do {
            _ = try await MobileLibraryIndex.load(Data("{}".utf8))
            XCTFail("无效摘要不应产生空的搜索结果")
        } catch is DecodingError {}
    }

    /// 系统目录只展示进入操作，不能让用户进入保存必定失败的编辑器。
    func testSystemFolderUsesProtocolIdentity() throws {
        let toolbar = try XCTUnwrap(UUID(uuidString: "62b3a4bb-4826-4856-8fb2-cff155b7d801"))
        XCTAssertTrue(BookmarkFileMerge.isSystemRoot(toolbar))
        XCTAssertFalse(BookmarkFileMerge.isSystemRoot(UUID()))
    }

    /// 从匹配项进入子目录后，返回键沿实际父链移动。坏链不能重复添加相同的上级。
    func testMobileFolderTrail() {
        func folder(_ id: String, _ parent: String) -> UnifiedRow {
            UnifiedRow(id: id, title: id, kind: "folder", parent: parent, username: "", url: "", order: 0)
        }
        let root = folder("root", ""), inner = folder("inner", "root"), child = folder("child", "inner")
        let cycle = folder("cycle", "cycle"), orphan = folder("orphan", "missing")
        let index = MobileLibraryIndex(rows: [child, inner, root, cycle, orphan])
        XCTAssertEqual(index.trail(to: child).map(\.id), ["root", "inner", "child"])
        XCTAssertEqual(index.trail(to: cycle).map(\.id), ["cycle"])
        XCTAssertEqual(index.trail(to: orphan).map(\.id), ["orphan"])
    }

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

    /// 解锁页在短屏和软键盘下收起多余间距，大屏限制额外留白。
    func testUnlockSpacingUsesAvailableHeight() {
        XCTAssertEqual(MobileVaultLayout.unlockExtraHeight(available: 340), 0)
        XCTAssertEqual(MobileVaultLayout.unlockExtraHeight(available: 680), 0)
        XCTAssertEqual(MobileVaultLayout.unlockExtraHeight(available: 800), 30)
        XCTAssertEqual(MobileVaultLayout.unlockExtraHeight(available: 1200), 56)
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
        XCTAssertEqual(remote.source, "服务器 · example.org:8443")
        // 服务入口不能被误当作保险库名称，保留真实主机用于识别。
        for path in ["dav", "WebDAV"] {
            let root = MobileVaultLabel(VaultLocation(display: "https://example.org/\(path)/", permission: nil))
            XCTAssertEqual(root.name, "example.org")
            XCTAssertEqual(root.source, "服务器")
        }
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
        for guidance in ["无法解锁，请核对主密码或恢复密钥。", "与服务器的连接已中断。",
                         "请输入完整的服务器地址，包含 https:// 或 http://。", "HTTP 仅支持局域网 IP 地址，其他地址请使用 HTTPS。",
                         "请输入以 https:// 开头的服务器地址。", "无法确认目录为空，请检查服务器地址和访问权限。"] {
            XCTAssertEqual(VaultLandingFeedback.message(for: PBError.invalid(guidance)), guidance)
        }
    }

    /// 服务器登录与保险库主密码分开说明，内部版本检查及未知诊断不能原样展示。
    func testMobileVaultMessagesDescribeTheNextStep() {
        let login = PBError.invalid("无法打开远端保险库，请检查地址和访问凭据。")
        XCTAssertEqual(VaultLandingFeedback.message(for: login), "无法打开保险库，请检查服务器地址、用户名和密码。")
        let readOnly = PBError.invalid("服务未提供强 ETag，此保险库只读。")
        let message = MobileVaultFeedback.message(for: readOnly)
        XCTAssertTrue(message.contains("只能查看"))
        XCTAssertFalse(message.contains("ETag"))
        let diagnostic = PBError.invalid("private https://example.test/secret/")
        XCTAssertEqual(MobileVaultFeedback.message(for: diagnostic, fallback: "请检查连接。"), "请检查连接。")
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
