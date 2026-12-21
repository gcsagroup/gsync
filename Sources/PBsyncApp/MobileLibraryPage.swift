// 手机端只搜索当前空间的摘要。保留目录分页，搜索时才载入跨目录的索引，不解密条目详情。
import Foundation
import PBsyncCore

struct MobileLibraryIndex: Sendable {
    private let rows: [UnifiedRow]
    private let folders: [String: UnifiedRow]

    init(rows: [UnifiedRow]) {
        self.rows = rows
        folders = Dictionary(rows.filter { $0.kind == "folder" }.map { ($0.id, $0) },
                             uniquingKeysWith: { first, _ in first })
    }

    static func load(_ data: Data) async throws -> Self {
        try Task.checkCancellation()
        return Self(rows: try JSONDecoder().decode([UnifiedRow].self, from: data))
    }

    func matches(_ query: String) async throws -> [UnifiedRow] {
        let term = query.trimmingCharacters(in: .whitespacesAndNewlines)
        guard !term.isEmpty else { return [] }
        return try rows.filter { row in
            try Task.checkCancellation()
            return row.title.localizedCaseInsensitiveContains(term) ||
                row.username.localizedCaseInsensitiveContains(term) || row.url.localizedCaseInsensitiveContains(term)
        }
    }

    /// 从全库搜索进入文件夹时重新建立上级路径。异常循环和缺失父级不能导致无限回退。
    func trail(to folder: UnifiedRow) -> [UnifiedRow] {
        var path = [UnifiedRow](), seen = Set<String>()
        var current: UnifiedRow? = folder
        while let row = current, seen.insert(row.id).inserted {
            path.append(row)
            current = folders[row.parent]
        }
        return path.reversed()
    }
}

#if os(iOS)
import SwiftUI

/// 目录与搜索共用行和操作。输入法占用底部时收起悬浮按钮，避免遮挡最后一条结果。
@MainActor struct MobileLibraryPage: View {
    @ObservedObject var model: UnifiedVaultModel
    @Binding var composing: Bool
    let create: (String) -> Void
    let edit: (UnifiedRow) -> Void
    let recover: (UnifiedRow) -> Void
    @FocusState private var focused: Bool
    @State private var index: MobileLibraryIndex?
    @State private var indexedVersion: UUID?
    @State private var results = [UnifiedRow]()
    @State private var completed: Search?
    @State private var failed = false
    @State private var recovery: UnifiedRow?

    private struct Search: Equatable {
        let version: UUID
        let query: String
    }
    private var request: Search {
        Search(version: model.listVersion, query: model.search.trimmingCharacters(in: .whitespacesAndNewlines))
    }
    private var searching: Bool { !request.query.isEmpty }
    private var waiting: Bool { searching && completed != request }
    private var visible: [UnifiedRow] { searching ? (waiting ? [] : results) : model.rows }
    private var nested: Bool { model.trash || !model.trail.isEmpty }
    private var title: String {
        if model.trash { return "回收站" }
        return model.trail.last?.title ?? (model.books ? "收藏夹" : "密码库")
    }
    private var addTitle: String { model.books ? "新增收藏" : "新增账号" }

    var body: some View {
        VStack(spacing: 0) {
            header
            searchBar
            ZStack(alignment: .bottomTrailing) {
                entries
                if !model.trash && !focused {
                    Button { create(model.books ? "bookmark" : "login") } label: {
                        Image(systemName: "plus").font(.title2.weight(.medium)).foregroundStyle(.white)
                            .frame(width: 56, height: 56)
                            .background(pbsyncAccent, in: RoundedRectangle(cornerRadius: 19))
                            .shadow(color: .black.opacity(0.14), radius: 5, y: 3)
                    }
                    .accessibilityLabel(addTitle).padding(18)
                }
            }
        }
        .buttonStyle(.plain)
        .onChange(of: focused) { _, value in composing = value }
        .onDisappear { composing = false }
        .task(id: request) { await filter(request) }
        .confirmationDialog("恢复这条记录？", isPresented: Binding(
            get: { recovery != nil }, set: { if !$0 { recovery = nil } }
        ), titleVisibility: .visible, presenting: recovery) { row in
            Button("恢复条目") { recover(row) }
        } message: { row in Text(row.title) }
    }

    // 同一版本只读一次摘要。快速连续输入、切库、同步刷新后均禁止旧结果覆盖新列表。
    private func filter(_ search: Search) async {
        failed = false
        guard !search.query.isEmpty else {
            index = nil
            results = []
            completed = nil
            return
        }
        do {
            try await Task.sleep(for: .milliseconds(150))
            if indexedVersion != search.version || index == nil {
                let snapshot: MobileLibraryIndex
                if model.books && !model.trash {
                    let data = try await model.call("list", ["books": true, "trash": false])
                    snapshot = try await MobileLibraryIndex.load(data)
                } else { snapshot = MobileLibraryIndex(rows: model.rows) }
                guard !Task.isCancelled, request == search else { return }
                index = snapshot
                indexedVersion = search.version
            }
            let matches = try await index?.matches(search.query) ?? []
            guard !Task.isCancelled, request == search else { return }
            results = matches
        } catch {
            guard !Task.isCancelled, request == search else { return }
            failed = true
            results = []
        }
        completed = search
    }

    private var header: some View {
        HStack(spacing: 0) {
            if nested {
                Button {
                    focused = false
                    model.browseDirectory(model.trash ? model.trail : Array(model.trail.dropLast()))
                } label: {
                    Image(systemName: "chevron.left").foregroundStyle(pbsyncAccent)
                        .frame(width: 44, height: 48).contentShape(Rectangle())
                }.accessibilityLabel(model.trash ? "返回条目" : "返回上一级")
            }
            VStack(alignment: .leading, spacing: 3) {
                HStack(spacing: 6) {
                    Text(title).font(nested ? .callout.weight(.semibold) : .headline).lineLimit(1)
                        .foregroundStyle(.primary).accessibilityAddTraits(.isHeader)
                    if !waiting && !failed {
                        Text("\(visible.count)\(!searching && model.more ? "+" : "") 项")
                            .font(.caption).foregroundStyle(.secondary).fixedSize()
                    }
                }
                if !nested, let location = model.recent {
                    Text(MobileVaultLabel(location).name).font(.footnote).lineLimit(1)
                        .truncationMode(.middle).foregroundStyle(.secondary)
                }
            }.frame(maxWidth: .infinity, alignment: .leading)
            if model.busy || waiting { ProgressView().padding(.horizontal, 6) }
            Button(action: model.lock) {
                Image(systemName: "lock.fill").frame(width: 44, height: 48).contentShape(Rectangle())
            }.accessibilityLabel("锁定").foregroundStyle(pbsyncAccent)
            if !model.trash {
                Menu {
                    Button(addTitle, systemImage: "plus") { create(model.books ? "bookmark" : "login") }
                    if model.books { Button("新建文件夹", systemImage: "folder.badge.plus") { create("folder") } }
                    Button("回收站", systemImage: "trash") { model.browseDirectory(model.trail, trash: true) }
                } label: {
                    Image(systemName: "ellipsis").frame(width: 44, height: 48).contentShape(Rectangle())
                }.accessibilityLabel("保险库操作").foregroundStyle(pbsyncAccent)
            }
        }
        .padding(.leading, nested ? 2 : 18).padding(.trailing, 6).padding(.vertical, nested ? 4 : 8)
    }

    private var searchBar: some View {
        HStack(spacing: 8) {
            Image(systemName: "magnifyingglass").foregroundStyle(.secondary)
            TextField(model.trash ? "搜索回收站" : model.books ? "搜索标题、网址" : "搜索标题、用户名或网址", text: $model.search)
                .focused($focused).textInputAutocapitalization(.never).autocorrectionDisabled()
                .submitLabel(.search).onSubmit { focused = false }
            if !model.search.isEmpty {
                Button { model.search = "" } label: {
                    Image(systemName: "xmark.circle.fill").foregroundStyle(.secondary).frame(width: 44, height: 44)
                }.accessibilityLabel("清除搜索")
            }
        }
        .padding(.leading, 14).padding(.trailing, 4).frame(minHeight: 48)
        .background(pbsyncAccent.opacity(0.05), in: RoundedRectangle(cornerRadius: 16))
        .overlay(RoundedRectangle(cornerRadius: 16).stroke(pbsyncAccent.opacity(focused ? 1 : 0.18)))
        .padding(.horizontal, 16).padding(.vertical, 4)
    }

    private var entries: some View {
        List {
            ForEach(visible) { row in
                entry(row)
                    .listRowInsets(EdgeInsets(top: 0, leading: 18, bottom: 0, trailing: 8))
            }
            if model.more && !searching {
                Button { model.run { try await model.load(append: true) } } label: {
                    Text("显示更多收藏").frame(maxWidth: .infinity, minHeight: 48)
                        .foregroundStyle(pbsyncAccent).contentShape(Rectangle())
                }
            }
        }
        .listStyle(.plain).scrollDismissesKeyboard(.interactively)
        .contentMargins(.bottom, focused || model.trash ? 8 : 88, for: .scrollContent)
        .overlay {
            if visible.isEmpty && !waiting && !model.busy {
                Text(failed ? "搜索失败，请重试" : searching ? "没有匹配的条目" :
                        model.trash ? "回收站为空" : model.books ? "这里还没有收藏" : "还没有保存账号")
                    .foregroundStyle(.secondary).padding().allowsHitTesting(false)
            }
        }
    }

    private func open(_ row: UnifiedRow) {
        focused = false
        if model.trash { recovery = row }
        else if row.kind == "folder" {
            let destination = searching ? index?.trail(to: row) ?? [row] : model.trail + [row]
            model.browseDirectory(destination)
        } else { edit(row) }
    }

    private func entry(_ row: UnifiedRow) -> some View {
        let folder = row.kind == "folder"
        let systemFolder = folder && UUID(uuidString: row.id).map(BookmarkFileMerge.isSystemRoot) == true
        let address = row.url.hasPrefix("https://") ? String(row.url.dropFirst(8)) : row.url
        let detail = row.username.isEmpty ? address : row.username
        return HStack(spacing: 0) {
            Button { open(row) } label: {
                HStack(spacing: 12) {
                    Image(systemName: folder ? "folder.fill" : model.books ? "globe" : "key.fill")
                        .font(.title3).foregroundStyle(pbsyncAccent).frame(width: 42, height: 42)
                        .background(pbsyncAccent.opacity(0.1), in: RoundedRectangle(cornerRadius: 13))
                    VStack(alignment: .leading, spacing: 4) {
                        Text(row.title).font(.subheadline.weight(.medium)).lineLimit(2)
                        if !detail.isEmpty {
                            Text(detail).font(.footnote).foregroundStyle(.secondary).lineLimit(1).truncationMode(.middle)
                        }
                    }.multilineTextAlignment(.leading)
                }.padding(.vertical, 10).frame(maxWidth: .infinity, minHeight: 68, alignment: .leading)
                    .contentShape(Rectangle())
            }
            if model.trash {
                Button { recovery = row } label: {
                    Image(systemName: "arrow.uturn.backward").foregroundStyle(pbsyncAccent)
                        .frame(width: 44, height: 48).contentShape(Rectangle())
                }.accessibilityLabel("恢复条目")
            } else if systemFolder {
                Button { open(row) } label: {
                    Image(systemName: "chevron.right").foregroundStyle(.secondary)
                        .frame(width: 44, height: 48).contentShape(Rectangle())
                }.accessibilityLabel("打开文件夹")
            } else {
                Menu {
                    if folder { Button("打开文件夹", systemImage: "folder") { open(row) } }
                    if !row.username.isEmpty {
                        Button("复制用户名", systemImage: "person.crop.circle") { AppModel.copyLocal(row.username) }
                    }
                    if !row.url.isEmpty {
                        Button("复制网址", systemImage: "link") { AppModel.copyLocal(row.url) }
                    }
                    Button("查看与编辑", systemImage: "pencil") { focused = false; edit(row) }
                } label: {
                    Image(systemName: "ellipsis").foregroundStyle(pbsyncAccent)
                        .frame(width: 44, height: 48).contentShape(Rectangle())
                }.accessibilityLabel(row.title + "，更多操作")
            }
        }
    }
}
#endif
