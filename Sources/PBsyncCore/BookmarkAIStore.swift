import Foundation

/// 各端共用的加密收藏字段；网址变化后，旧摘要不再作为当前内容显示。
public struct BookmarkAIRecord: Codable, Sendable {
    public enum Status: String, Codable, Sendable { case complete, pending }
    public let status: Status
    public let urls: [String]
    public let summary: String?
    public let points: [String]?
    public let summaryQuotes: [String]?
    public let pointQuotes: [[String]]?
    public let reason: String?

    public let evidenceVersion: Int?

    public init(classification: AIClassification) {
        urls = classification.urls; summary = classification.summary; points = classification.points
        summaryQuotes = classification.summaryQuotes; pointQuotes = classification.pointQuotes
        reason = nil; status = .complete; evidenceVersion = 2
    }

    public init(urls: [String], reason: String) {
        self.urls = urls; self.reason = reason; summary = nil; points = nil
        summaryQuotes = nil; pointQuotes = nil; status = .pending; evidenceVersion = nil
    }

    private enum CodingKeys: String, CodingKey { case status, urls, summary, points, summaryQuotes, pointQuotes, reason, evidenceVersion }
    public init(from decoder: Decoder) throws {
        let fields = try decoder.container(keyedBy: CodingKeys.self)
        urls = try fields.decode([String].self, forKey: .urls)
        let savedStatus = try fields.decode(Status.self, forKey: .status)
        let version = try? fields.decode(Int.self, forKey: .evidenceVersion)
        if savedStatus == .complete, version == 2 {
            status = .complete; evidenceVersion = 2
            summaryQuotes = try fields.decode([String].self, forKey: .summaryQuotes)
            pointQuotes = try fields.decode([[String]].self, forKey: .pointQuotes)
            summary = try fields.decode(String.self, forKey: .summary)
            points = try fields.decode([String].self, forKey: .points); reason = nil
        } else {
            status = .pending; evidenceVersion = nil; summary = nil; points = nil
            summaryQuotes = nil; pointQuotes = nil
            if savedStatus == .complete {
                reason = version == 1 ? "旧记录仅保存了原文摘录，请重新分析生成摘要。" : "旧摘要尚未核对原文，请重新阅读全文。"
            } else {
                reason = try fields.decodeIfPresent(String.self, forKey: .reason)
            }
        }
    }

    var verified: Bool {
        guard status == .complete, evidenceVersion == 2, let summary, let points, let summaryQuotes, let pointQuotes,
              !summaryQuotes.isEmpty, points.count == pointQuotes.count, pointQuotes.allSatisfy({ !$0.isEmpty }) else { return false }
        return ([summary] + points + summaryQuotes + pointQuotes.flatMap { $0 }).allSatisfy { !$0.trimmingCharacters(in: .whitespacesAndNewlines).isEmpty }
    }

    public static let field = "bookmarkAI"
    public static func current(in item: Item) -> Self? {
        guard item.kind == .bookmark, let raw = item.fields[field],
              let record = try? JSONDecoder().decode(Self.self, from: Data(raw.utf8)),
              record.urls == item.urls else { return nil }
        switch record.status {
        case .complete:
            guard record.verified else { return nil }
        case .pending:
            guard let reason = record.reason, !reason.trimmingCharacters(in: .whitespacesAndNewlines).isEmpty else { return nil }
        }
        return record
    }
}

public struct AIFolder: Identifiable, Codable, Sendable, Hashable {
    public let id: UUID
    public let name: String

    public static func list(in state: SpaceState) -> [Self] {
        let live = state.current
        return state.items.filter { $0.kind == .folder }.map { item in
            var parts = [item.title], visited: Set<UUID> = [item.id]
            var cursor = item.parentID
            while let id = cursor, visited.insert(id).inserted, let row = live[id], !row.deleted, row.item.kind == .folder {
                parts.append(row.item.title); cursor = row.item.parentID
            }
            return Self(id: item.id, name: parts.reversed().joined(separator: " / "))
        }.sorted { ($0.name, $0.id.uuidString) < ($1.name, $1.id.uuidString) }
    }
}

public enum AIDestination: Hashable, Sendable { case folder(AIFolder), new(String) }

public struct AIBookmarkMove: Sendable {
    public let itemID: UUID
    public let revision: UUID
    public let destination: AIDestination
    public init(itemID: UUID, revision: UUID, destination: AIDestination) {
        self.itemID = itemID; self.revision = revision; self.destination = destination
    }
}

extension VaultStore {
    @discardableResult public func saveBookmarkAnalysis(_ record: BookmarkAIRecord, itemID: UUID, expected: UUID) throws -> UUID {
        try Task.checkCancellation()
        return try transaction { state in
            guard state.kind == .bookmarks, let current = state.current[itemID], !current.deleted,
                  current.id == expected, current.item.kind == .bookmark, current.item.urls == record.urls else { throw PBError.conflict }
            if record.status == .complete {
                guard record.verified else { throw PBError.damaged }
            }
            var item = current.item
            item.fields[BookmarkAIRecord.field] = String(decoding: try Coding.encode(record), as: UTF8.self)
            if item == current.item { return current.id }
            try Task.checkCancellation()
            return try append(item, deleted: false, now: Date(), to: &state).id
        }
    }

    /// 同批目录和移动在一次事务中提交。预览以后有变化时整批退出。
    public func applyBookmarkMoves(_ moves: [AIBookmarkMove]) throws {
        guard !moves.isEmpty else { return }
        try Task.checkCancellation()
        try transaction { state in
            let live = state.current, folders = Set(AIFolder.list(in: state))
            guard state.kind == .bookmarks, Set(moves.map(\.itemID)).count == moves.count else { throw PBError.conflict }
            var created: [String: UUID] = [:]
            var siblings = Dictionary(grouping: state.items, by: \.parentID).mapValues { $0.map(\.order).max() ?? -1 }
            func nextOrder(_ parent: UUID?) throws -> Int64 {
                let last = siblings[parent] ?? -1
                guard last < Int64.max else { throw PBError.invalid("目录顺序超出限制。") }
                siblings[parent] = last + 1
                return last + 1
            }
            for move in moves {
                try Task.checkCancellation()
                guard let row = live[move.itemID], !row.deleted, row.id == move.revision,
                      BookmarkAIRecord.current(in: row.item)?.status == .complete else { throw PBError.conflict }
                let parent: UUID
                switch move.destination {
                case .folder(let folder):
                    guard folders.contains(folder), let target = live[folder.id]?.item,
                          state.effectiveParent(of: target, live: live) == target.parentID else { throw PBError.conflict }
                    parent = folder.id
                case .new(let raw):
                    let name = raw.trimmingCharacters(in: .whitespacesAndNewlines)
                    guard !name.isEmpty, name.utf8.count <= 256, name.rangeOfCharacter(from: .controlCharacters) == nil else {
                        throw PBError.invalid("请输入有效的新目录名称。")
                    }
                    if let cached = created[name] { parent = cached }
                    else if let folder = state.items.first(where: { $0.kind == .folder && $0.parentID == nil && $0.title == name }) {
                        parent = folder.id
                    } else {
                        let folder = Item(kind: .folder, title: name, order: try nextOrder(nil))
                        _ = try append(folder, deleted: false, now: Date(), to: &state)
                        created[name] = folder.id; parent = folder.id
                    }
                }
                if row.item.parentID == parent { continue }
                var item = row.item
                item.parentID = parent; item.order = try nextOrder(parent)
                _ = try append(item, deleted: false, now: Date(), to: &state)
            }
        }
    }
}
