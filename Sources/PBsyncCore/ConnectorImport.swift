// 只解码本地连接器返回的数据包，不执行来源工具，也不向外部数据库写回。
import Foundation

/// 从来源库和条目的稳定身份生成可重复导入的本地预览。
public enum ConnectorImport {
    private struct Package: Decodable { var schema: Int; var source: String; var items: [Record]; var warnings: [String] }
    private struct Record: Decodable {
        var sourceID: String; var title: String; var kind: ItemKind; var urls: [String]; var fields: [String: String]
        var notes: String; var tags: [String]; var attachments: [File]; var raw: Data
    }
    private struct File: Decodable { var name: String; var mediaType: String; var data: Data }

    // 空的来源库标识会让不同连接共享同一身份空间。仅检查非空，保留原始名称参与匹配。
    static func validateSource(_ source: String) throws {
        let parts = source.split(separator: ":", maxSplits: 1, omittingEmptySubsequences: false)
        guard parts.count == 2, parts[0] == "1password" || parts[0] == "keepass",
              !String(parts[1]).trimmingCharacters(in: .whitespacesAndNewlines).isEmpty else { throw PBError.unsupported }
    }

    // 包解析与连接后的三方合并共用同一身份规则，避免手工构造的预览绕过来源检查。
    static func itemID(source: String, externalID: String) throws -> UUID {
        guard externalID.utf8.count < 256, !externalID.trimmingCharacters(in: .whitespacesAndNewlines).isEmpty else {
            throw PBError.invalid("来源条目缺少稳定身份。")
        }
        return Coding.stableID(source + ":" + externalID)
    }

    /// 先核对整批身份，再计算附件摘要。任何一项重复或无效时不返回部分预览。
    public static func parse(_ data: Data) throws -> ImportPreview {
        let package = try Coding.decode(Package.self, from: data)
        guard package.schema == 1, package.items.count <= 100_000 else { throw PBError.unsupported }
        try validateSource(package.source)
        let ids = try package.items.map { try itemID(source: package.source, externalID: $0.sourceID) }
        guard Set(ids).count == ids.count else { throw PBError.invalid("来源包含重复的条目身份。") }
        var items: [Item] = []
        items.reserveCapacity(ids.count)
        for (index, record) in package.items.enumerated() {
            let attachments = try record.attachments.enumerated().map { index, file -> Attachment in
                var attachment = try Attachment(name: file.name, mediaType: file.mediaType, data: file.data)
                attachment.id = Coding.stableID(package.source + ":" + record.sourceID + ":attachment:\(index):" + attachment.digest)
                return attachment
            }
            let item = Item(id: ids[index], kind: record.kind, title: record.title, order: Int64(index),
                            urls: record.urls, fields: record.fields, notes: record.notes, tags: record.tags,
                            attachments: attachments, sourceData: [package.source: record.raw,
                                                                   "pbsync.external-id": Data(record.sourceID.utf8)])
            try item.validate(in: .vault); items.append(item)
        }
        return ImportPreview(items: items, warnings: package.warnings, source: package.source)
    }
}
