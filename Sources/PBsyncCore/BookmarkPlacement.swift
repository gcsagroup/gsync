// 保险库内部的收藏排序。仅改动来源和目标的直接子项，不通过浏览器接口写回。
import Foundation

extension VaultStore {
    /// 一次保存移动和同级顺序，避免同步读到只挪了一半的目录。
    public func placeBookmark(_ id: UUID, in parent: UUID?, before anchor: UUID? = nil) throws {
        _ = try transaction(persistIf: { $0 }) { state -> Bool in
            let live = state.current
            guard state.kind == .bookmarks, let current = live[id], !current.deleted,
                  current.item.fields["browserRoot"] == nil else { throw PBError.unsupported }
            var cursor = parent
            var visited: Set<UUID> = [id]
            while let folderID = cursor {
                guard visited.insert(folderID).inserted, let folder = live[folderID],
                      !folder.deleted, folder.item.kind == .folder else {
                    throw PBError.invalid("目标文件夹已不存在，或会形成循环。")
                }
                cursor = folder.item.parentID
            }
            let oldParent = state.effectiveParent(of: current.item, live: live)
            // 两个非根目录均已验证父链，只看直接子项即可。涉及根目录时仍按显示规则收纳孤立项，
            // 同一原始父目录的有效性只核对一次，缓存不跨事务保留。
            var validParents: [UUID: Bool] = [:]
            var source: [Item] = [], target: [Item] = []
            for revision in live.values where !revision.deleted && revision.item.id != id {
                let item = revision.item
                var folder = item.parentID
                if (oldParent == nil || parent == nil), let raw = folder {
                    if validParents[raw] == nil {
                        validParents[raw] = state.effectiveParent(of: item, live: live) != nil
                    }
                    if validParents[raw] == false { folder = nil }
                }
                if folder == parent { target.append(item) }
                else if folder == oldParent { source.append(item) }
            }
            target.sort(by: SpaceState.displayOrder)
            let index: Int
            if let anchor {
                guard let found = target.firstIndex(where: { $0.id == anchor }) else { throw PBError.conflict }
                index = found
            } else { index = target.count }
            // 保留外部同步带来的稀疏排序值。目标邻居没有变化时，不制造整组修订或重写加密文件。
            // 原始父引用已失效时仍要真正移回根目录。
            if current.item.parentID == parent,
               index == 0 || SpaceState.displayOrder(target[index - 1], current.item),
               index == target.count || SpaceState.displayOrder(current.item, target[index]) {
                return false
            }
            var item = current.item
            item.parentID = parent
            target.insert(item, at: index)
            source.sort(by: SpaceState.displayOrder)
            var clock = state.revisions.lazy.map(\.time).max() ?? LogicalTime(milliseconds: 0)
            var revisions: [Revision] = []
            for group in [source, target] {
                for (offset, original) in group.enumerated() {
                    guard let base = live[original.id] else { throw PBError.damaged }
                    var changed = original
                    changed.order = Int64(offset)
                    if changed == base.item { continue }
                    clock = clock.next()
                    revisions.append(Revision(deviceID: deviceID, time: clock, parents: [base.id], item: changed))
                }
            }
            guard !revisions.isEmpty else { return false }
            try state.merge(revisions)
            return true
        }
    }
}
