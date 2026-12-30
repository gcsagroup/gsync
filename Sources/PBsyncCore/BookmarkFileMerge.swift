// 文件交换仅计算应追加的收藏节点。匹配和排序都限于本次快照，不改写原条目。
import Foundation

/// 文件交换没有可靠的删除事件。按目录和出现次数合并，只添加确实缺少的节点；
/// 不把来源缺项当成删除，也不重排、覆盖已存在的用户书签。
public enum BookmarkFileMerge {
    private static let roots: [String: UUID] = [
        "toolbar": UUID(uuidString: "62b3a4bb-4826-4856-8fb2-cff155b7d801")!,
        "other": UUID(uuidString: "62b3a4bb-4826-4856-8fb2-cff155b7d802")!,
        "mobile": UUID(uuidString: "62b3a4bb-4826-4856-8fb2-cff155b7d803")!,
        "menu": UUID(uuidString: "62b3a4bb-4826-4856-8fb2-cff155b7d804")!
    ]

    /// 主应用用协议标识识别只读的系统根目录。用户命名相同的文件夹仍允许编辑。
    public static func isSystemRoot(_ id: UUID) -> Bool {
        roots.values.contains(id)
    }

    private static func role(_ item: Item, imported: Bool) -> String? {
        guard item.kind == .folder else { return nil }
        if let role = roots.first(where: { $0.value == item.id })?.key { return role }
        if let role = item.fields["browserRoot"], roots[role] != nil { return role }
        guard imported, item.parentID == nil else { return nil }
        switch item.title {
        case "个人收藏", "Favorites", "书签栏", "书签工具栏", "Bookmarks Bar": return "toolbar"
        case "其他书签", "Other Bookmarks": return "other"
        case "书签菜单", "Bookmarks Menu": return "menu"
        default: return nil
        }
    }

    // 相同标题的网址在不同目录中互不抵消。保留网址数组及其顺序，不用拼接的字符串作键。
    private struct MatchKey: Hashable {
        let parent: UUID?
        let kind: ItemKind
        let title: String
        let urls: [String]

        init(_ item: Item, parent: UUID?) {
            self.parent = parent
            kind = item.kind
            title = item.title
            urls = item.urls
        }
    }

    /// 按来源出现次数匹配已有节点。重复身份、无效父目录和不可追加的序号都在写入之前拒绝。
    public static func additions(_ preview: ImportPreview, to state: SpaceState) throws -> [Item] {
        guard state.kind == .bookmarks else { throw PBError.unsupported }
        let incoming = preview.items, existing = state.items
        guard Set(incoming.map(\.id)).count == incoming.count else { throw PBError.damaged }
        let folders = Set(incoming.compactMap { $0.kind == .folder ? $0.id : nil })
        var grouped = Dictionary(grouping: incoming, by: \.parentID)
        for key in grouped.keys {
            if let key, !folders.contains(key) { throw PBError.damaged }
            grouped[key]?.sort { $0.order < $1.order }
        }
        var consumed = Set<UUID>(), visited = Set<UUID>(), result: [Item] = []
        var lastOrder: [UUID?: Int64] = [:]
        var matches: [MatchKey: [UUID]] = [:]
        var rootIDs: [String: [UUID]] = [:]
        // state.items 已按序号和身份排序，倒序入栈后可依次取出最早的未匹配项。
        for item in existing.reversed() {
            lastOrder[item.parentID] = max(lastOrder[item.parentID] ?? -1, item.order)
            matches[MatchKey(item, parent: item.parentID), default: []].append(item.id)
            if let name = role(item, imported: false) {
                rootIDs[name, default: []].append(item.id)
            }
        }
        func visit(_ item: Item, parent: UUID?, depth: Int) throws {
            guard depth < 64, visited.insert(item.id).inserted else { throw PBError.damaged }
            try item.validate(in: .bookmarks)
            var destination = parent
            var match: UUID?
            if item.parentID == nil, let rootRole = role(item, imported: true) {
                let candidates = (rootIDs[rootRole] ?? []).filter { !consumed.contains($0) }
                guard candidates.count <= 1 else { throw PBError.conflict }
                match = candidates.first
            } else if parent == nil, item.parentID == nil {
                destination = rootIDs["other"]?.last
            }
            if match == nil {
                let key = MatchKey(item, parent: destination)
                while let candidate = matches[key]?.popLast() {
                    if !consumed.contains(candidate) { match = candidate; break }
                }
            }
            let target: UUID
            if let match { consumed.insert(match); target = match }
            else {
                var added = item
                // 文件中的身份不能覆盖本机任意旧节点；本机身份只由精确匹配复用。
                added.id = UUID(); added.parentID = destination
                // 只有实际追加才需要下一个序号，已有最大序号的目录仍允许重复导入相同内容。
                let last = lastOrder[destination] ?? -1
                guard last < Int64.max else { throw PBError.conflict }
                added.order = last + 1
                lastOrder[destination] = added.order
                target = added.id; result.append(added)
            }
            for child in grouped[item.id] ?? [] { try visit(child, parent: target, depth: depth + 1) }
        }
        for root in grouped[nil] ?? [] { try visit(root, parent: nil, depth: 0) }
        guard visited.count == incoming.count else { throw PBError.damaged }
        return result
    }
}

extension VaultStore {
    /// 在同一次事务中计算差异和追加条目，返回新增数量。
    public func mergeBookmarkFile(_ preview: ImportPreview) throws -> Int {
        try transaction { state in
            let additions = try BookmarkFileMerge.additions(preview, to: state)
            for item in additions { _ = try append(item, deleted: false, now: Date(), to: &state) }
            return additions.count
        }
    }
}
