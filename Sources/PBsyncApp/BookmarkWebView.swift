import SwiftUI
import UniformTypeIdentifiers
import PBsyncCore

struct BookmarkWebView: View {
    @Environment(\.dismiss) private var dismiss
    @EnvironmentObject private var model: AppModel
    @State private var showAI = false
    let bookmarks: [WebBookmark]
    @State private var selection: Set<String> = []
    @State private var action = WebAction.check
    @State private var results: [String: WebExportResult] = [:]
    @State private var expanded: Set<String> = []
    @State private var choosing = false
    @State private var job: Task<Void, Never>?
    @State private var notice = ""

    var body: some View {
        VStack(alignment: .leading, spacing: 12) {
            HStack {
                Text("网页工具").font(.title2.bold())
                Spacer()
                Button("AI 整理") { showAI = true }.disabled(job != nil)
                Button("完成") { dismiss() }
            }
            Picker("操作", selection: $action) {
                ForEach(WebAction.allCases, id: \.self) { Text($0.label).tag($0) }
            }.pickerStyle(.segmented).disabled(job != nil)
            HStack {
                Button(selection.count == bookmarks.count ? "取消全选" : "全选") {
                    selection = selection.count == bookmarks.count ? [] : Set(bookmarks.map(\.id))
                }.disabled(job != nil)
                Text("已选 \(selection.count) / \(bookmarks.count)").foregroundStyle(.secondary)
                Spacer()
            }
            List(bookmarks) { row in
                VStack(alignment: .leading, spacing: 6) {
                    Button {
                        if !selection.insert(row.id).inserted { selection.remove(row.id) }
                    } label: {
                        HStack {
                            Image(systemName: selection.contains(row.id) ? "checkmark.circle.fill" : "circle").foregroundStyle(.tint)
                            VStack(alignment: .leading, spacing: 3) {
                                Text(row.title).lineLimit(1)
                                Text(row.address).font(.caption).foregroundStyle(.secondary).lineLimit(1)
                                if let result = results[row.id] {
                                    Text(result.summary).font(.callout)
                                    if !result.usageChecked { Text("未能核对样式资源").font(.caption) }
                                }
                            }
                            Spacer()
                        }.contentShape(Rectangle())
                    }.buttonStyle(.plain).disabled(job != nil)
                    if let issues = results[row.id]?.issues, !issues.isEmpty {
                        let open = expanded.contains(row.id)
                        Button {
                            if !expanded.insert(row.id).inserted { expanded.remove(row.id) }
                        } label: {
                            Label("\(open ? "收起" : "展开")缺失资源（\(issues.count) 项）",
                                  systemImage: open ? "chevron.down" : "chevron.right")
                        }
                        .buttonStyle(.borderless)
                        .accessibilityIdentifier("web-issues-" + row.id)
                        if open {
                            ForEach(issues) { issue in
                                VStack(alignment: .leading, spacing: 3) {
                                    Text(issue.name).font(.callout.bold())
                                    Text(issue.url).font(.caption).foregroundStyle(.secondary)
                                    Text(issue.reason).font(.callout)
                                }.textSelection(.enabled).padding(.leading, 16)
                            }
                        }
                    }
                }
            }.listStyle(.plain)
            Text(notice.isEmpty ? "每批最多同时处理 4 个网址。HTML 可离线打开，Markdown 图片随文件保存。" : notice)
                .font(.footnote).foregroundStyle(.secondary)
            HStack {
                if job != nil {
                    ProgressView()
                    Text("\(results.count) / \(selection.count)")
                    Spacer()
                    Button("取消任务") { job?.cancel() }
                } else {
                    Spacer()
                    Button(action == .check ? "开始检测" : "选择保存文件夹…") {
                        if action == .check { start(nil) } else { choosing = true }
                    }.buttonStyle(.borderedProminent).disabled(selection.isEmpty)
                }
            }
        }.padding()
        #if os(macOS)
        .frame(minWidth: 480, idealWidth: 570, minHeight: 380, idealHeight: 500)
        #endif
        .fileImporter(isPresented: $choosing, allowedContentTypes: [.folder]) { result in
            switch result {
            case .success(let folder): start(folder)
            case .failure(let error): if (error as NSError).code != NSUserCancelledError { notice = error.localizedDescription }
            }
        }
        .sheet(isPresented: $showAI) {
            if let id = model.selectedID, model.current?.kind == .bookmarks {
                BookmarkAIView(spaceID: id, item: nil, folder: model.selectedFolder).id(model.sensitivePresentationID)
            }
        }
        .onDisappear { job?.cancel() }
    }

    private func start(_ parent: URL?) {
        let included = bookmarks.filter { selection.contains($0.id) }
        let mode = action
        results = [:]; expanded = []; notice = ""
        job = Task { @MainActor in
            let scoped = parent?.startAccessingSecurityScopedResource() == true
            defer { if scoped { parent?.stopAccessingSecurityScopedResource() }; job = nil }
            var folder: URL?
            if let parent {
                let target = parent.appendingPathComponent("Gsync-" + UUID().uuidString.prefix(8), isDirectory: true)
                do { try FileManager.default.createDirectory(at: target, withIntermediateDirectories: false); folder = target }
                catch { notice = error.localizedDescription; return }
            }
            await BookmarkWeb.runReporting(included, action: mode, directory: folder) { row, status in
                await MainActor.run { results[row.id] = status }
            }
            let message = Task.isCancelled ? "已取消，已完成 \(results.count) 项" : "已完成 \(results.count) 项"
            notice = message + (folder.map { " · " + $0.lastPathComponent } ?? "")
        }
    }
}
