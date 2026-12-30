// 外部来源仅参与本地三方比对。写回候选交给调用方单独确认，本模块不修改来源文件。
import Foundation

/// 本次预览或合并的统计与可写回字段。冲突、缺失及不支持的修改均不覆盖本地记录。
public struct SourceChanges: Sendable {
    public var imported = 0
    public var conflicts = 0
    public var missing = 0
    public var unsupported = 0
    public var patches: [[String: String]] = []
}

private let baselineKey = "pbsync.source-digest"

// 排序只在本地生效，基线也不是来源内容，两者都不应制造差异。
private func fingerprint(_ value: Item) throws -> Data {
    var normalized = value
    normalized.order = 0
    normalized.sourceData.removeValue(forKey: baselineKey)
    return Data(Crypto.digest(try Coding.encode(normalized)).utf8)
}

// 只生成来源工具能表达的字段。候选必须能还原全部本地修改，避免仅写回部分差异。
private func sourcePatch(_ sourceID: String, local: Item, remote: Item, localDigest: Data) throws -> [String: String]? {
    var patch = ["sourceID": sourceID]
    var projected = remote
    for key in ["username", "password"] where local.fields[key] != remote.fields[key] {
        patch[key] = local.fields[key] ?? ""
        projected.fields[key] = local.fields[key]
    }
    if local.title != remote.title { patch["title"] = local.title; projected.title = local.title }
    if local.notes != remote.notes { patch["notes"] = local.notes; projected.notes = local.notes }
    if local.urls != remote.urls, local.urls.count <= 1 {
        patch["url"] = local.urls.first ?? ""
        projected.urls = local.urls
    }
    guard patch.count > 1, try fingerprint(projected) == localDigest else { return nil }
    return patch
}

extension VaultStore {
    /// 预览只修改内存副本。应用时在写锁内重读本地版本，基线与条目一起加密和同步。
    public func reconcileSource(_ incoming: ImportPreview, apply: Bool) throws -> SourceChanges {
        try ConnectorImport.validateSource(incoming.source)
        guard incoming.items.count <= 100_000 else { throw PBError.unsupported }
        var state = try snapshot()
        guard state.kind == .vault else { throw PBError.invalid("请先解锁目标保险库。") }
        let present = Set(incoming.items.lazy.map(\.id))
        guard present.count == incoming.items.count else { throw PBError.conflict }
        // 来源快照在两次比对之间不可变，身份和包含附件的摘要只需计算一次。
        let identities = try incoming.items.map { item -> (rawID: Data, sourceID: String, digest: Data) in
            guard item.sourceData[incoming.source] != nil, let rawID = item.sourceData["pbsync.external-id"],
                  let sourceID = String(data: rawID, encoding: .utf8),
                  try ConnectorImport.itemID(source: incoming.source, externalID: sourceID) == item.id else { throw PBError.damaged }
            return (rawID, sourceID, try fingerprint(item))
        }
        func compare(_ state: inout SpaceState, merge: Bool) throws -> SourceChanges {
            guard state.kind == .vault else { throw PBError.invalid("请先解锁目标保险库。") }
            var result = SourceChanges()
            let before = state.current
            result.missing = before.values.lazy.filter {
                !$0.deleted && $0.item.sourceData[incoming.source] != nil && !present.contains($0.item.id)
            }.count
            var changes: [Item] = []
            for (item, identity) in zip(incoming.items, identities) {
                var remote = item
                let (rawID, sourceID, digest) = identity
                if let revision = before[remote.id] {
                    var local = revision.item
                    guard !revision.deleted else { result.conflicts += 1; continue }
                    // 兼容此前手动迁入的条目。没有可核对的基线时保守处理。
                    if local.sourceData["pbsync.external-id"] == nil { local.sourceData["pbsync.external-id"] = rawID }
                    let localDigest = try fingerprint(local)
                    let previous = local.sourceData[baselineKey]
                    if localDigest == digest, previous == digest { continue }
                    if localDigest != digest && localDigest != previous {
                        guard previous == digest else { result.conflicts += 1; continue }
                        guard let patch = try sourcePatch(sourceID, local: local, remote: remote, localDigest: localDigest) else {
                            result.unsupported += 1; continue
                        }
                        result.patches.append(patch)
                        continue
                    }
                    remote.order = local.order
                }
                result.imported += 1
                if merge {
                    remote.sourceData[baselineKey] = digest
                    changes.append(remote)
                }
            }
            // 本批每个条目只出现一次，父修订都来自同一快照。按输入顺序推进时钟，整批只校验、排序一次历史。
            if !changes.isEmpty {
                var clock = state.revisions.lazy.map(\.time).max() ?? LogicalTime(milliseconds: 0)
                let revisions = changes.map { item -> Revision in
                    clock = clock.next()
                    let parents = before[item.id].map { [$0.id] } ?? []
                    return Revision(deviceID: deviceID, time: clock, parents: parents, item: item)
                }
                try state.merge(revisions)
            }
            return result
        }
        // 无变更时跳过写事务。真正应用只在锁内构造修订，预览仍完整验证可合并性。
        let preview = try compare(&state, merge: !apply)
        guard apply, preview.imported > 0 else { return preview }
        return try transaction { locked in try compare(&locked, merge: true) }
    }
}
