// 手机附件只保存导航目标和指定修订的元数据，不把详情中的账号、口令或备注带入页面状态。
import Foundation
import PBsyncCore

/// 库内条目标识离开本次解锁会话后失效，收藏夹与密码库共用同一套附件页面。
struct MobileAttachmentTarget: Hashable, Sendable {
    let item: String
    let books: Bool
    let epoch: UUID
}

/// 同名文件由 ID 区分。空文件在统一格式中可能省略 remoteSize。
struct MobileAttachmentFile: Decodable, Identifiable, Hashable, Sendable {
    let id: String
    let name: String
    let remoteSize: Int?

    var kind: MobileAttachmentKind? { MobileAttachmentKind(name: name) }

    /// 标题只隐藏末段扩展名。保留 .env 等点文件和多段名称中的版本号，下载、解码仍用原名。
    var displayName: String {
        guard let dot = name.lastIndex(of: "."), name.index(after: dot) != name.endIndex else { return name }
        let start = name.lastIndex(where: { $0 == "/" || $0 == "\\" }).map { name.index(after: $0) } ?? name.startIndex
        guard dot > start, !name[start..<dot].trimmingCharacters(in: .whitespacesAndNewlines).isEmpty else { return name }
        return String(name[..<dot])
    }

    /// 仅用短的字母数字后缀标注图标，不尝试读取或执行未知类型。
    var badge: String {
        let suffix = (name as NSString).pathExtension
        guard (1...5).contains(suffix.utf8.count),
              suffix.allSatisfy({ $0.isASCII && ($0.isLetter || $0.isNumber) }) else { return "FILE" }
        return suffix.uppercased()
    }

    /// 系统保存框只接收建议文件名，不能把跨端导入的目录或控制字符作为目标路径。
    var downloadName: String {
        let leaf = name.components(separatedBy: CharacterSet(charactersIn: "/\\")).last ?? ""
        let clean = leaf.components(separatedBy: CharacterSet.controlCharacters.union(CharacterSet(charactersIn: ":")))
            .joined(separator: "_").trimmingCharacters(in: .whitespacesAndNewlines)
        return clean.isEmpty || clean == "." || clean == ".." ? "附件" : clean
    }
}

/// 详情查询与增删回执使用同一种修订结构，页面只能使用原目标的新清单。
struct MobileAttachmentSnapshot {
    let target: MobileAttachmentTarget
    let version: String
    let files: [MobileAttachmentFile]

    private struct Revision: Decodable {
        struct Item: Decodable {
            let id: String
            let attachments: [MobileAttachmentFile]
        }
        let id: String
        let deleted: Bool
        let item: Item
    }

    init(response: Data, target: MobileAttachmentTarget) throws {
        let revision = try JSONDecoder().decode(Revision.self, from: response)
        guard !revision.deleted, revision.item.id == target.item else { throw PBError.conflict }
        let parts = revision.item.attachments
        // 与原生层的清单上限一致。按 ID 去重，同名文件仍可分别预览和下载。
        guard !revision.id.isEmpty, parts.count <= 100 else { throw PBError.damaged }
        var identities = Set<String>()
        for part in parts {
            guard !part.id.isEmpty, identities.insert(part.id).inserted,
                  MobileAttachmentData.validName(part.name),
                  (0...MobileAttachmentData.limit).contains(part.remoteSize ?? 0)
            else { throw PBError.damaged }
        }
        self.target = target
        version = revision.id
        files = parts
    }

    /// 新增请求不传已有附件 ID，即使文件名相同也由原生层分配新 ID。
    func addRequest(name: String, data: Data) throws -> [String: Any] {
        guard files.count < 100 else { throw PBError.invalid("附件数量已达上限。") }
        guard MobileAttachmentData.validName(name) else { throw PBError.invalid("附件名称无效或过长，请重新选择。") }
        guard data.count <= MobileAttachmentData.limit else { throw PBError.invalid("每个附件不能超过 10 MB。") }
        return ["id": target.item, "books": target.books, "expected": version,
                "name": name, "data": data.base64EncodedString()]
    }

    func selection(_ file: MobileAttachmentFile) -> MobileAttachmentSelection {
        MobileAttachmentSelection(target: target, version: version, file: file)
    }
}

/// 预览、下载和删除均核对同一条目修订。同步替换后不得用旧文件名读取新内容。
struct MobileAttachmentSelection: Hashable, Sendable {
    let target: MobileAttachmentTarget
    let version: String
    let file: MobileAttachmentFile

    var request: [String: Any] {
        ["id": target.item, "books": target.books, "expected": version, "attachment": file.id]
    }

    #if os(iOS)
    /// 读取和解码都可能晚于页面返回或锁定，旧会话的明文不能交给新页面。
    @MainActor func bytes(using model: UnifiedVaultModel) async throws -> Data {
        try Task.checkCancellation()
        guard target.epoch == model.epoch else { throw PBError.locked }
        let response = try await model.call("attachment", request)
        let data = try await MobileAttachmentData.decode(response, expectedSize: file.remoteSize ?? 0)
        try Task.checkCancellation()
        guard target.epoch == model.epoch else { throw PBError.locked }
        return data
    }
    #endif
}

/// 新增账号只在本次解锁内持有系统选择的 URL 和内容摘要。重复选择同一文件也分配不同的卡片 ID。
struct MobileDraftFile: Hashable, Sendable {
    let file: MobileAttachmentFile
    let epoch: UUID
    let digest: String
    private let url: URL

    init(url: URL, epoch: UUID) async throws {
        let name = url.lastPathComponent
        guard url.isFileURL, MobileAttachmentData.validName(name) else {
            throw PBError.invalid("附件名称无效或过长，请重新选择。")
        }
        let data = try await MobileAttachmentData.read(url)
        self.url = url
        self.epoch = epoch
        digest = Crypto.digest(data)
        file = MobileAttachmentFile(id: UUID().uuidString, name: name, remoteSize: data.count)
    }

    /// 选择后若文件发生变化，不允许把未预览的新内容写入账号。
    func bytes() async throws -> Data {
        let data = try await MobileAttachmentData.read(url)
        guard Crypto.digest(data) == digest else { throw PBError.invalid("附件内容已变化，请移除后重新选择。") }
        return data
    }
}

#if os(iOS)
/// 预览和卡片区分库内修订与表单临时文件。只有库内修订能下载或执行删除操作。
enum MobileAttachmentContent: Hashable, Identifiable, Sendable {
    case stored(MobileAttachmentSelection)
    case draft(MobileDraftFile)

    var id: String { file.id }
    var file: MobileAttachmentFile {
        switch self {
        case .stored(let selection): return selection.file
        case .draft(let pending): return pending.file
        }
    }
    var epoch: UUID {
        switch self {
        case .stored(let selection): return selection.target.epoch
        case .draft(let pending): return pending.epoch
        }
    }

    /// 文件提供方可能在锁定后才返回。校验会话代次后才交给预览解码。
    @MainActor func bytes(using model: UnifiedVaultModel) async throws -> Data {
        switch self {
        case .stored(let selection): return try await selection.bytes(using: model)
        case .draft(let pending):
            guard model.epoch == epoch else { throw PBError.locked }
            let data = try await pending.bytes()
            try Task.checkCancellation()
            guard model.epoch == epoch else { throw PBError.locked }
            return data
        }
    }
}
#endif

/// 文件提供方与原生桥接共用单件 10 MiB 上限。读取只使用系统选择的 URL，不创建明文临时文件。
enum MobileAttachmentData {
    static let limit = 10 * 1024 * 1024

    /// 原生格式按 UTF-8 字节限制名称，避免多字节名称直到保存时才被拒绝。
    static func validName(_ name: String) -> Bool {
        !name.isEmpty && name.utf8.count <= 1024
    }

    /// 离开预览后不再解码旧响应。合法的 Base64 仍需与选中修订中的字节数一致。
    static func decode(_ response: Data, expectedSize: Int) async throws -> Data {
        try Task.checkCancellation()
        guard (0...limit).contains(expectedSize) else { throw PBError.damaged }
        let data = try JSONDecoder().decode(Data.self, from: response)
        guard data.count == expectedSize else { throw PBError.damaged }
        return data
    }

    /// 文档提供方可能短读，必须读到 EOF。多读一个字节以区分刚好达到上限和超限。
    static func read(_ url: URL) async throws -> Data {
        try Task.checkCancellation()
        let granted = url.startAccessingSecurityScopedResource()
        defer { if granted { url.stopAccessingSecurityScopedResource() } }
        let handle = try FileHandle(forReadingFrom: url)
        defer { try? handle.close() }
        var bytes = Data()
        while let chunk = try handle.read(upToCount: min(262144, limit - bytes.count + 1)), !chunk.isEmpty {
            try Task.checkCancellation()
            bytes.append(chunk)
            guard bytes.count <= limit else { throw PBError.invalid("每个附件不能超过 10 MB。") }
        }
        return bytes
    }
}
