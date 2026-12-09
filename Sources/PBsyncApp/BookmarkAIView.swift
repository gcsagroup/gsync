import SwiftUI
import PBsyncCore

/// 无密钥的回环模型只需保存地址和名称。远端配置、带查询参数的地址以及密钥始终放在系统钥匙串。
struct BookmarkAISettingsStore {
    private let account: String
    private let defaults: UserDefaults
    init(root: URL, defaults: UserDefaults = .standard) {
        account = "bookmarkAI." + Crypto.digest(Data(root.standardizedFileURL.path.utf8))
        self.defaults = defaults
    }

    private var active: BookmarkAIProvider {
        defaults.string(forKey: account + ".activeProvider").flatMap(BookmarkAIProvider.init(rawValue:)) ?? .custom
    }

    private func storageKey(_ provider: BookmarkAIProvider) -> String {
        // 原版本的本机与兼容服务继续使用同一条配置。
        provider == .custom || provider == .openai ? account : account + "." + provider.rawValue
    }

    func load(provider: BookmarkAIProvider? = nil, interactive: Bool = false) throws -> BookmarkAIService? {
        let selected = provider ?? active
        let key = storageKey(selected)
        if let local = defaults.dictionary(forKey: key),
           let endpoint = local["endpoint"] as? String, let name = local["model"] as? String {
            var service = BookmarkAIService()
            service.provider = (local["provider"] as? String).flatMap(BookmarkAIProvider.init(rawValue:))
                ?? (selected == .openai ? .custom : selected)
            service.endpoint = endpoint
            service.model = name
            return service
        }
        guard defaults.bool(forKey: key + ".protected"),
              let data = try Keychain.read(account: key, allowInteraction: interactive) else { return nil }
        let service = try Coding.decode(BookmarkAIService.self, from: data)
        guard storageKey(service.provider) == key else { throw PBError.invalid("保存的配置与所选服务不匹配。") }
        return service
    }

    func save(_ service: BookmarkAIService) throws {
        let url = try service.validatedURL()
        let key = storageKey(service.provider)
        let loopback = ["localhost", "127.0.0.1", "::1", "[::1]"].contains(url.host?.lowercased() ?? "")
        if loopback && service.secret.isEmpty && url.query == nil {
            if defaults.bool(forKey: key + ".protected") { try Keychain.remove(account: key) }
            defaults.set(["endpoint": service.endpoint, "model": service.model, "provider": service.provider.rawValue], forKey: key)
            defaults.removeObject(forKey: key + ".protected")
        } else {
            try Keychain.save(Coding.encode(service), account: key)
            defaults.set(true, forKey: key + ".protected")
            defaults.removeObject(forKey: key)
        }
        defaults.set(service.provider.rawValue, forKey: account + ".activeProvider")
    }
}

private enum AIScope: String, CaseIterable { case single = "单条收藏", folder = "文件夹", all = "全部收藏" }

private struct AIPreview: Identifiable {
    let id: UUID
    let revision: UUID
    let record: BookmarkAIRecord
    let reason: String
    var selected: Bool
    var folder: AIFolder?
    var newName: String
}

private struct OriginalPassages<Content: View>: View {
    let count: Int
    @ViewBuilder var content: () -> Content
    @State private var expanded = false

    var body: some View {
        VStack(alignment: .leading, spacing: 5) {
            Button {
                expanded.toggle()
            } label: {
                Label("核对原文（\(count) 段）", systemImage: expanded ? "chevron.down" : "chevron.right")
            }
            .buttonStyle(.borderless)
            .accessibilityValue(expanded ? "已展开" : "已收起")
            if expanded { content() }
        }.font(.caption)
    }
}

struct BookmarkAISummaryView: View {
    let item: Item
    var body: some View {
        if let record = BookmarkAIRecord.current(in: item) {
            if record.status == .pending {
                Label("待补读 · " + (record.reason ?? "未读完正文"), systemImage: "clock")
                    .font(.callout).foregroundStyle(.secondary)
            } else {
                VStack(alignment: .leading, spacing: 6) {
                    Text("AI 摘要").font(.headline)
                    if let summary = record.summary, let quotes = record.summaryQuotes {
                        claim(summary, quotes: quotes)
                    }
                    ForEach(Array(zip(record.points ?? [], record.pointQuotes ?? []).enumerated()), id: \.offset) { _, pair in
                        claim(pair.0, quotes: pair.1)
                    }
                }.font(.callout).textSelection(.enabled)
            }
        }
    }

    private func claim(_ text: String, quotes: [String]) -> some View {
        VStack(alignment: .leading, spacing: 3) {
            Text(verbatim: text)
            OriginalPassages(count: quotes.count) {
                ForEach(Array(quotes.enumerated()), id: \.offset) { _, quote in
                    Text(verbatim: quote).frame(maxWidth: .infinity, alignment: .leading)
                }
            }.id(text)
        }
    }
}

struct BookmarkAIView: View {
    @EnvironmentObject private var model: AppModel
    @Environment(\.dismiss) private var dismiss
    let spaceID: UUID
    @State private var scope: AIScope
    @State private var single: UUID?
    @State private var folder: UUID?
    @State private var service = BookmarkAIService()
    @State private var configuring = false
    @State private var preview: [AIPreview] = []
    @State private var report: AIFolderReport?
    @State private var reportEvidence: [UUID: String] = [:]
    @State private var reportCount = 0
    @State private var notice = ""
    @State private var progress = ""
    @State private var job: Task<Void, Never>?
    @State private var sessionID = ""
    @State private var remoteConsent = false

    init(spaceID: UUID, item: UUID?, folder: UUID?) {
        self.spaceID = spaceID
        _scope = State(initialValue: item != nil ? .single : (folder == nil ? .all : .folder))
        _single = State(initialValue: item); _folder = State(initialValue: folder)
    }
    private var state: SpaceState? { model.states[spaceID] }
    private var folders: [AIFolder] { state.map(AIFolder.list) ?? [] }
    private var all: [Item] { state?.items.filter { $0.kind == .bookmark } ?? [] }
    private var rows: [Item] {
        switch scope {
        case .single: return all.filter { $0.id == single }
        case .all: return all
        case .folder:
            guard let folder, let state else { return [] }
            let live = state.current
            return all.filter { item in
                var parent = item.parentID, seen: Set<UUID> = []
                while let id = parent, seen.insert(id).inserted, let row = live[id], !row.deleted {
                    if id == folder { return true }
                    parent = row.item.parentID
                }
                return false
            }
        }
    }
    private var protected: Bool {
        guard let host = URL(string: service.endpoint)?.host?.lowercased() else { return true }
        return !["localhost", "127.0.0.1", "[::1]", "::1"].contains(host)
    }
    private var active: Bool {
        model.selectedID == spaceID && model.states[spaceID]?.kind == .bookmarks && model.spaceSession(spaceID) == sessionID
    }
    private var enabled: Bool { job == nil && !rows.isEmpty && (try? service.validatedURL()) != nil && (!protected || remoteConsent) }

    var body: some View {
        VStack(alignment: .leading, spacing: 10) {
            HStack {
                Text("AI 整理收藏夹").font(.title2.bold()); Spacer()
                Button("模型设置") { configuring = true }.disabled(job != nil)
                Button("完成") { dismiss() }
            }
            if !service.model.isEmpty {
                Text("当前模型 · " + service.model)
                    .font(.footnote).foregroundStyle(.secondary)
                    .accessibilityIdentifier("ai-active-model")
            }
            Picker("处理范围", selection: $scope) {
                ForEach(AIScope.allCases, id: \.self) { Text($0.rawValue).tag($0) }
            }.pickerStyle(.segmented).disabled(job != nil)
            scopePicker.disabled(job != nil)
            if service.endpoint.isEmpty {
                Text("请先在模型设置中填写本机或云端模型接口。").font(.footnote).foregroundStyle(.secondary)
            }
            if protected && !service.endpoint.isEmpty {
                Toggle("允许将所选收藏的正文、目录名和摘要发送到 \(URL(string: service.endpoint)?.host ?? "所选服务")", isOn: $remoteConsent)
                    .font(.footnote).disabled(job != nil)
            }
            HStack {
                Button("阅读全文并分析") { start() }.buttonStyle(.borderedProminent).disabled(!enabled)
                if scope != .single {
                    Button("归纳已读收藏") { summarize() }.disabled(!enabled || !rows.contains { BookmarkAIRecord.current(in: $0)?.status == .complete })
                }
                if job != nil { Spacer(); Button("取消") { job?.cancel() } }
            }
            if !progress.isEmpty { HStack { ProgressView().controlSize(.small); Text(progress).font(.footnote) } }
            if !notice.isEmpty { Text(notice).font(.callout).accessibilityIdentifier("ai-notice") }
            List {
                if let report, reportCurrent { reportSection(report) }
                Section("收藏（\(rows.count)）") {
                    ForEach(rows) { item in
                        VStack(alignment: .leading, spacing: 6) {
                            Text(item.title).font(.headline)
                            sourceLinks(item)
                            BookmarkAISummaryView(item: item)
                            if let value = preview.first(where: { $0.id == item.id }), value.record.status == .complete {
                                controls(item, row: Binding(get: { preview.first { $0.id == item.id } ?? value },
                                    set: { update in if let i = preview.firstIndex(where: { $0.id == item.id }) { preview[i] = update } }))
                            }
                        }.padding(.vertical, 4)
                    }
                }
            }.listStyle(.plain)
            if preview.contains(where: { $0.record.status == .complete }) {
                HStack {
                    Button("全选建议") { for i in preview.indices where preview[i].record.status == .complete { preview[i].selected = true } }
                    Button("全部跳过") { for i in preview.indices { preview[i].selected = false } }
                    Spacer()
                    Button("确认移动（\(preview.filter(\.selected).count)）") { apply() }
                        .buttonStyle(.borderedProminent).disabled(!preview.contains(where: \.selected))
                }.disabled(job != nil)
            }
        }
        .padding()
        #if os(macOS)
        .frame(minWidth: 580, idealWidth: 690, minHeight: 490, idealHeight: 670)
        #endif
        .onAppear {
            sessionID = model.spaceSession(spaceID)
            if single == nil { single = all.first?.id }
            if folder == nil { folder = folders.first?.id }
            reloadSettings()
        }
        .onChange(of: model.bookmarkAISettingsRevision) { _, _ in
            reloadSettings()
        }
        .onDisappear { job?.cancel(); service.secret = ""; remoteConsent = false }
        .onChange(of: scope) { _, _ in reset() }
        .onChange(of: single) { _, _ in reset() }
        .onChange(of: folder) { _, _ in reset() }
        .onChange(of: model.selectedID) { _, id in if id != spaceID { job?.cancel(); dismiss() } }
        .sheet(isPresented: $configuring) {
            BookmarkAISettings()
        }
    }

    private func reloadSettings() {
        remoteConsent = false
        do {
            service = try BookmarkAISettingsStore(root: model.root).load() ?? BookmarkAIService()
        } catch {
            service = BookmarkAIService()
            notice = "可在模型设置中读取本机配置。"
        }
    }

    @ViewBuilder private var scopePicker: some View {
        switch scope {
        case .all: EmptyView()
        case .single:
            Picker("收藏", selection: $single) {
                if all.isEmpty { Text("暂无收藏").tag(nil as UUID?) }
                ForEach(all) { Text($0.title).tag(Optional($0.id)) }
            }
        case .folder:
            Picker("文件夹（含子目录）", selection: $folder) {
                if folders.isEmpty { Text("暂无文件夹").tag(nil as UUID?) }
                ForEach(folders) { Text($0.name).tag(Optional($0.id)) }
            }
        }
    }

    private func reset() { preview = []; report = nil; reportEvidence = [:]; notice = "" }

    private func sourceLinks(_ item: Item) -> some View {
        ForEach(Array(item.urls.enumerated()), id: \.offset) { _, raw in
            if CredentialPolicy.safeBookmarkURL(raw), let url = URL(string: raw) {
                Link(raw, destination: url).font(.caption).lineLimit(1)
            }
        }
    }

    private func controls(_ item: Item, row: Binding<AIPreview>) -> some View {
        VStack(alignment: .leading, spacing: 5) {
            Toggle("采用此分类", isOn: row.selected)
            let original = folders.first(where: { $0.id == item.parentID })?.name ?? "根目录"
            Text("原目录 · " + original).font(.caption).foregroundStyle(.secondary)
            Text("分类依据 · " + row.wrappedValue.reason).font(.callout)
            Picker("目标目录", selection: row.folder) {
                ForEach(folders) { Text($0.name).tag(Optional($0)) }
                Text("新建目录…").tag(nil as AIFolder?)
            }
            if row.wrappedValue.folder == nil { TextField("新目录名称", text: row.newName) }
        }.disabled(job != nil)
    }

    private var reportCurrent: Bool {
        let included = rows.compactMap { item -> (UUID, String)? in
            guard BookmarkAIRecord.current(in: item)?.status == .complete, let value = item.fields[BookmarkAIRecord.field] else { return nil }
            return (item.id, value)
        }
        return reportCount == rows.count && Dictionary(uniqueKeysWithValues: included) == reportEvidence
    }
    @ViewBuilder private func reportSection(_ result: AIFolderReport) -> some View {
        let citations = (result.themes + result.differences).flatMap(\.citations)
        let materials = Dictionary(grouping: citations, by: \.sourceNumber)
        Section("文件夹归纳 · 已读 \(reportEvidence.count) / \(reportCount) 条，引用 \(materials.count) 条") {
            ForEach(materials.keys.sorted(), id: \.self) { number in
                if let source = materials[number]?.first?.source, let uuid = UUID(uuidString: source),
                   let item = state?.current[uuid]?.item {
                    Text("材料\(number) · " + item.title).font(.caption)
                }
            }
            if result.themes.isEmpty { Text("原文中未找到有依据的共同点。").font(.callout) }
            reportLines(reportEvidence.count == 1 ? "主要结论" : "共同点", lines: result.themes)
            if reportEvidence.count > 1 && result.differences.isEmpty {
                Text("原文中未找到有依据的结论差异。").font(.callout)
            }
            reportLines("结论差异", lines: result.differences)
        }
    }
    @ViewBuilder private func reportLines(_ title: String, lines: [AIReportLine]) -> some View {
        if !lines.isEmpty {
            VStack(alignment: .leading, spacing: 10) {
                Text(title).font(.headline)
                ForEach(Array(lines.enumerated()), id: \.offset) { _, line in
                    VStack(alignment: .leading, spacing: 5) {
                        if let topic = line.topic { Text(verbatim: topic).textSelection(.enabled) }
                        OriginalPassages(count: line.citations.count) {
                            ForEach(Array(line.citations.enumerated()), id: \.offset) { _, citation in
                                VStack(alignment: .leading, spacing: 3) {
                                    if let uuid = UUID(uuidString: citation.source), let item = state?.current[uuid]?.item {
                                        Text("材料\(citation.sourceNumber) · " + item.title).bold()
                                        Text(verbatim: citation.text).textSelection(.enabled)
                                        sourceLinks(item)
                                    }
                                }.frame(maxWidth: .infinity, alignment: .leading)
                            }
                        }
                        .id(line.text)
                    }
                }
            }.id(title)
        }
    }

    private func checkActive() throws {
        try Task.checkCancellation()
        guard active else { throw PBError.locked }
    }
    private func begin(_ operation: @escaping @MainActor () async throws -> Void) {
        guard active, job == nil else { return }
        model.touch(); notice = ""
        let token = UUID()
        let task = Task { @MainActor in
            defer {
                progress = ""; job = nil
                model.bookmarkAnalysisTasks[spaceID]?.removeValue(forKey: token)
                if model.bookmarkAnalysisTasks[spaceID]?.isEmpty == true { model.bookmarkAnalysisTasks.removeValue(forKey: spaceID) }
            }
            do { try await operation() }
            catch {
                if Task.isCancelled { notice = "已取消，已完成的摘要已保存。" }
                else if active { notice = (error as? PBError)?.localizedDescription ?? "未能完成，请检查连接后重试。" }
            }
        }
        job = task
        model.bookmarkAnalysisTasks[spaceID, default: [:]][token] = task
    }

    private func start() {
        guard enabled, let state, let store = model.stores[spaceID] else { return }
        let selected = rows, versions = state.current, candidates = folders, config = service
        reset()
        begin {
            for (index, item) in selected.enumerated() {
                try checkActive()
                guard let baseline = versions[item.id] else { continue }
                let prefix = "\(index + 1) / \(selected.count) · " + item.title
                progress = prefix + " · 正在读取全文"
                let record: BookmarkAIRecord
                var destination: AIFolder?, newName = "", reason = ""
                do {
                    let result = try await BookmarkAI.analyze(urls: item.urls, folders: candidates, service: config) { part, total in
                        await MainActor.run { if active { progress = prefix + " · 阅读第 \(part) / \(total) 段" } }
                    }
                    record = BookmarkAIRecord(classification: result)
                    destination = candidates.first { $0.id == UUID(uuidString: result.folderId) }; newName = result.newFolder; reason = result.reason
                } catch {
                    try checkActive()
                    reason = (error as? PBError)?.localizedDescription ?? "连接中断，未能完成全文分析。"
                    record = BookmarkAIRecord(urls: item.urls, reason: reason)
                }
                try checkActive()
                let revision = try await store.saveBookmarkAnalysis(record, itemID: item.id, expected: baseline.id)
                try checkActive()
                try await model.refresh(spaceID, userActivity: false); model.requestSync(spaceID)
                preview.append(AIPreview(id: item.id, revision: revision, record: record, reason: reason,
                                         selected: record.status == .complete, folder: destination, newName: newName))
            }
            let good = preview.filter { $0.record.status == .complete }.count
            notice = "已读完 \(good) / \(selected.count) 条，待补读 \(selected.count - good) 条。"
        }
    }

    private func summarize() {
        let included = rows.compactMap { item in BookmarkAIRecord.current(in: item).flatMap { AIReportSource(id: item.id, record: $0) } }
        let evidence = Dictionary(uniqueKeysWithValues: rows.compactMap { item -> (UUID, String)? in
            guard BookmarkAIRecord.current(in: item)?.status == .complete, let field = item.fields[BookmarkAIRecord.field] else { return nil }
            return (item.id, field)
        })
        let count = rows.count, config = service
        begin {
            progress = "正在归纳 \(included.count) 条已读收藏"
            let result = try await BookmarkAI.summarize(included, service: config)
            try checkActive()
            try await model.refresh(spaceID, userActivity: false)
            reportCount = count; reportEvidence = evidence
            guard reportCurrent else { report = nil; throw PBError.conflict }
            report = result
        }
    }

    private func apply() {
        guard let store = model.stores[spaceID] else { return }
        let picked = preview.filter(\.selected)
        begin {
            try checkActive()
            let moves = picked.map { row -> AIBookmarkMove in
                let target: AIDestination
                if let folder = row.folder { target = .folder(folder) }
                else { target = .new(row.newName) }
                return AIBookmarkMove(itemID: row.id, revision: row.revision, destination: target)
            }
            try await store.applyBookmarkMoves(moves)
            try checkActive()
            try await model.refresh(spaceID); model.requestSync(spaceID)
            let ids = Set(picked.map(\.id)); preview.removeAll { ids.contains($0.id) }
            notice = "已确认 \(moves.count) 条目录建议。"
        }
    }
}

struct BookmarkAISettings: View {
    @EnvironmentObject private var model: AppModel
    @Environment(\.dismiss) private var dismiss
    @State private var draft = BookmarkAIService()
    @State private var notice = ""
    @State private var connectionTest: Task<Void, Never>?
    @State private var availableModels: [String] = []
    @State private var modelListNotice = ""
    @State private var modelRequest: Task<Void, Never>?
    private var store: BookmarkAISettingsStore { BookmarkAISettingsStore(root: model.root) }
    private var format: BookmarkAIProvider { draft.provider == .custom ? .openai : draft.provider }

    var body: some View {
        NavigationStack {
            Form {
                Section {
                    VStack(alignment: .leading, spacing: 6) {
                        Text("API 兼容格式")
                        Picker("API 兼容格式", selection: Binding(get: { format }, set: selectProvider)) {
                            ForEach([BookmarkAIProvider.openai, .claude, .gemini, .grok], id: \.self) { provider in
                                Text(provider.displayName).tag(provider)
                            }
                        }.labelsHidden().pickerStyle(.segmented).accessibilityIdentifier("ai-provider")
                    }
                    TextField("API 地址", text: Binding(get: { draft.endpoint }, set: {
                        if draft.endpoint != $0 { draft.secret = ""; draft.endpoint = $0 }
                    }), prompt: Text(draft.provider.defaultEndpoint.isEmpty ? "http://127.0.0.1:8000/v1" : draft.provider.defaultEndpoint))
                    .accessibilityIdentifier("ai-endpoint")
                    LabeledContent("模型名称") {
                        HStack {
                            TextField("模型名称", text: $draft.model, prompt: Text("服务中的模型 ID"))
                                .labelsHidden()
                                .accessibilityIdentifier("ai-model")
                            if modelRequest == nil {
                                Button("加载模型") { loadModels() }
                                    .fixedSize()
                                    .disabled((try? draft.validatedEndpoint()) == nil)
                                    .accessibilityIdentifier("ai-load-models")
                            } else {
                                Button("取消加载") { resetModelList() }
                                    .fixedSize()
                                    .accessibilityIdentifier("ai-cancel-load-models")
                            }
                        }.buttonStyle(.bordered)
                    }
                    if !availableModels.isEmpty {
                        Picker("可用模型", selection: Binding(get: {
                            availableModels.contains(draft.model) ? draft.model : ""
                        }, set: { value in
                            if !value.isEmpty { draft.model = value }
                        })) {
                            Text("选择模型…").tag("")
                            ForEach(availableModels, id: \.self) { name in
                                Text(name).tag(name).accessibilityIdentifier("ai-model-option-" + name)
                            }
                        }
                        .pickerStyle(.menu)
                        .accessibilityIdentifier("ai-model-picker")
                    }
                    if !modelListNotice.isEmpty {
                        Text(modelListNotice).font(.callout).foregroundStyle(.secondary)
                            .accessibilityIdentifier("ai-model-list-result")
                    }
                    SecureField("API 密钥", text: $draft.secret, prompt: Text("无需密钥时留空"))
                        .accessibilityIdentifier("ai-api-key")
                } header: {
                    Text("模型服务")
                } footer: {
                    Text("本机 Qwen 等 OpenAI 兼容服务可直接填 http://127.0.0.1:8000/v1。每种格式单独保存地址、模型和密钥，点「保存」后用于整理。密钥存入本机钥匙串。")
                }
                .autocorrectionDisabled()
                #if os(iOS)
                .textInputAutocapitalization(.never)
                #endif
                .disabled(connectionTest != nil)
                Section {
                    if connectionTest == nil {
                        Button("测试连接") { testConnection() }
                            .disabled(modelRequest != nil || (try? draft.validatedURL()) == nil)
                    } else {
                        HStack { ProgressView().controlSize(.small); Text("正在等待模型回复…") }
                    }
                    if !notice.isEmpty {
                        Text(notice).font(.callout).accessibilityIdentifier("ai-connection-result")
                    }
                } footer: {
                    Text("使用当前模型发送一段固定示例文字，验证模型能否正常回复。")
                }
            }.formStyle(.grouped).navigationTitle("AI 模型与 API").toolbar {
                ToolbarItem(placement: .cancellationAction) { Button("取消") { dismiss() } }
                ToolbarItem(placement: .confirmationAction) { Button("保存") {
                    do {
                        try store.save(draft)
                        model.bookmarkAISettingsRevision = UUID()
                        dismiss()
                    } catch { notice = error.localizedDescription }
                }.disabled(connectionTest != nil) }
            }
        }
        #if os(macOS)
        .frame(minWidth: 550, minHeight: 450)
        #endif
        .onAppear {
            do {
                if let saved = try store.load(interactive: true) { draft = saved }
                else { draft.provider = .openai; draft.endpoint = BookmarkAIProvider.openai.defaultEndpoint }
            }
            catch { notice = error.localizedDescription }
        }
        .onChange(of: draft.endpoint) { _, _ in notice = ""; resetModelList() }
        .onChange(of: draft.model) { _, _ in notice = "" }
        .onChange(of: draft.secret) { _, _ in notice = ""; resetModelList() }
        .onDisappear { connectionTest?.cancel(); modelRequest?.cancel() }
    }

    private func resetModelList() {
        modelRequest?.cancel()
        modelRequest = nil
        availableModels = []
        modelListNotice = ""
    }

    private func selectProvider(_ provider: BookmarkAIProvider) {
        guard format != provider else { return }
        resetModelList()
        notice = ""
        var fresh = BookmarkAIService()
        fresh.provider = provider
        fresh.endpoint = provider.defaultEndpoint
        draft = fresh
        do { draft = try store.load(provider: provider, interactive: true) ?? fresh }
        catch { notice = error.localizedDescription }
    }

    private func loadModels() {
        let service = draft
        resetModelList()
        modelRequest = Task { @MainActor in
            do {
                let names = try await BookmarkAI.availableModels(service: service)
                guard !Task.isCancelled else { return }
                availableModels = names
                if names.isEmpty { modelListNotice = "服务未返回可用模型，可以手动填写模型名称。" }
            } catch {
                guard !Task.isCancelled else { return }
                modelListNotice = "加载失败。\(error.localizedDescription)"
            }
            modelRequest = nil
        }
    }

    private func testConnection() {
        let service = draft
        notice = ""
        connectionTest = Task { @MainActor in
            defer { connectionTest = nil }
            do {
                try await BookmarkAI.testConnection(service: service)
                try Task.checkCancellation()
                notice = "连接成功，模型已返回有效结果。"
            } catch {
                if !Task.isCancelled { notice = error.localizedDescription }
            }
        }
    }
}
