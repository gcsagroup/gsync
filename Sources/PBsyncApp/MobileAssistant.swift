// 每个解锁会话独占一个助手。只有明确保存的服务设置可以跨锁定保留。
#if os(iOS)
import SwiftUI
import PBsyncCore

@MainActor final class MobileAssistant: ObservableObject {
    enum Sheet: String, Identifiable {
        case settings, models, selection, preview
        var id: String { rawValue }
    }
    struct Scope {
        let question: String
        let catalog: AssistantCatalog
        let related: [AssistantBookmark]
    }
    struct Line: Identifiable {
        let id = UUID()
        let text: String
        var user = false
        var details = [String]()
        var moves = [AssistantMove]()
        var generation: Int64 = 0
    }
    @Published private(set) var config = AssistantConfig()
    @Published private(set) var lines = [Line]()
    @Published private(set) var scope: Scope?
    @Published private(set) var progress = ""
    @Published private(set) var applying = false
    @Published var draft = ""
    @Published var sheet: Sheet?
    @Published var chosen = [AssistantBookmark]()
    var preview: Line?
    private weak var owner: UnifiedVaultModel?
    private var account = ""
    private var task: Task<Void, Never>?
    private var reader = AssistantPageReader()
    private var history = [AssistantTurn]()
    private var cached: (question: String, ids: [String], generation: Int64, answer: Line)?
    private var pendingQuestion: String?

    func start(_ model: UnifiedVaultModel, location: VaultLocation, identity: UUID) {
        stop()
        owner = model
        account = "vault.assistant." + Crypto.digest(Data((location.display + "\0" + identity.uuidString).utf8))
        do {
            if let data = try Keychain.read(account: account, allowInteraction: false) {
                config = try JSONDecoder().decode(AssistantConfig.self, from: data)
            }
        } catch { lines.append(Line(text: "无法读取模型设置，请重新填写。")) }
    }

    func stop() {
        task?.cancel()
        task = nil
        account = ""
        owner = nil
        sheet = nil
        preview = nil
        draft = ""
        progress = ""
        applying = false
        config = AssistantConfig()
        reader = AssistantPageReader()
        lines = []
        clearContext()
    }

    // 切换服务保留屏幕消息，清除后续请求可复用的历史和上次阅读授权。
    private func clearContext() {
        pendingQuestion = nil
        chosen = []
        scope = nil
        cached = nil
        history = []
    }

    func dismiss() {
        pendingQuestion = nil
        preview = nil
        sheet = nil
    }

    /// 保存成功后才更新聊天栏，并继续首次配置前发起的问题。
    func save(_ value: AssistantConfig) throws {
        guard owner != nil, !account.isEmpty, progress.isEmpty else { throw PBError.locked }
        _ = try value.endpoint(list: false)
        guard !value.model.isEmpty, value.model.utf16.count <= 256 else { throw PBError.invalid("请选择或输入模型名称。") }
        do { try Keychain.save(JSONEncoder().encode(value), account: account) }
        catch { throw PBError.invalid("模型设置保存失败，请重试。") }
        let question = pendingQuestion
        if value != config { clearContext() }
        config = value
        dismiss()
        if let question { send(question) }
    }

    func cancel() {
        guard !applying else { return }
        task?.cancel()
        task = nil
        progress = ""
        lines.append(Line(text: "已停止"))
    }

    /// 每次等待结束后先检查取消，旧会话不得把迟到的结果写入下一次解锁。
    private func run(_ title: String, work: @escaping @MainActor () async throws -> Void) {
        owner?.touch()
        progress = title
        task = Task {
            do { try Task.checkCancellation(); try await work() }
            catch {
                guard !Task.isCancelled else { return }
                let message: String
                if applying { message = "无法应用整理结果，请检查收藏是否有变化并重新整理。" }
                else if case PBError.invalid(let reason) = error { message = reason }
                else { message = "请求失败，请检查网络和模型设置后重试。" }
                lines.append(Line(text: message))
            }
            guard !Task.isCancelled else { return }
            applying = false
            progress = ""
            task = nil
        }
    }

    func send(_ value: String) {
        let question = value.trimmingCharacters(in: .whitespacesAndNewlines)
        guard let owner, progress.isEmpty, !question.isEmpty else { return }
        guard question.utf16.count <= 8000 else { lines.append(Line(text: "消息过长，请缩短后发送。")); return }
        if config.model.isEmpty {
            pendingQuestion = question
            sheet = .settings
            return
        }
        scope = nil
        chosen = []
        draft = ""
        lines.append(Line(text: question, user: true))
        if AssistantCatalog.requested(question) {
            run("正在查找收藏") { [self] in
                let data = try await owner.call("assistantCatalog", [:])
                try Task.checkCancellation()
                let (catalog, related) = try await AssistantCatalog.prepare(data, question: question)
                try Task.checkCancellation()
                chosen = Array((related.isEmpty ? catalog.articles : related).prefix(12))
                scope = Scope(question: question, catalog: catalog, related: related)
            }
            return
        }
        run("正在思考") { [self] in
            let turn = AssistantTurn(user: true, text: question)
            let answer = try await AssistantService.chat(config, history + [turn])
            try Task.checkCancellation()
            lines.append(Line(text: answer))
            history += [turn, AssistantTurn(user: false, text: answer)]
            while history.count > 12 || history.reduce(0, { $0 + $1.text.utf16.count }) > 24_000 {
                history.removeFirst(2)
            }
        }
    }

    /// 阅读记录留在本机，正文不会进入普通对话历史。只有完整成功的同版本分析才可复用。
    func read() {
        let items = chosen
        guard let scope, progress.isEmpty, (1...12).contains(items.count) else { return }
        self.scope = nil
        chosen = []
        dismiss()
        lines.append(Line(text: "阅读 \(items.count) 篇", user: true))
        let ids = items.map(\.id)
        let catalog = scope.catalog
        if let cached, cached.question == scope.question, cached.generation == catalog.generation, cached.ids == ids {
            let result = cached.answer
            lines.append(Line(text: result.text, details: result.details, moves: result.moves, generation: result.generation))
            return
        }
        run("正在阅读 \(items.count) 篇收藏") { [self] in
            let pages = try await reader.read(items.map(\.url))
            try Task.checkCancellation()
            let details = zip(items, pages).map { item, page in
                item.title + " · " + (page.text.isEmpty ? "未读完 · " + page.reason : "已读")
            }
            let count = pages.filter { !$0.text.isEmpty }.count
            let record = Line(text: "已读 \(count) / \(items.count) 篇", details: details)
            lines.append(record)
            guard count > 0 else { throw PBError.invalid("没能读完这些网页，请换一批收藏。") }
            progress = "正在分析"
            let prompt = try catalog.prompt(scope.question, items: items, pages: pages)
            let answer = try await AssistantService.chat(config, [AssistantTurn(user: true, text: prompt)])
            try Task.checkCancellation()
            var result = Line(text: answer)
            if AssistantCatalog.classification(scope.question) {
                let moves = try catalog.suggestions(answer, items: items, pages: pages)
                result = Line(text: AssistantMove.summary(moves),
                              moves: moves, generation: catalog.generation)
            }
            lines.append(result)
            if count == items.count {
                cached = (scope.question, ids, catalog.generation,
                          Line(text: result.text, details: details, moves: result.moves, generation: result.generation))
            }
        }
    }

    /// 用户点确认后提交一个原子事务。提交已开始时不可再用停止按钮误报取消。
    func apply(_ selected: Set<String>) {
        guard let owner, let preview, progress.isEmpty else { return }
        let moves = preview.moves.filter { selected.contains($0.id) }.map {
            ["id": $0.id, "folder": $0.folder, "newFolder": $0.newFolder]
        }
        guard !moves.isEmpty else { return }
        dismiss()
        applying = true
        run("正在整理收藏") { [self] in
            try Task.checkCancellation()
            _ = try await owner.call("classify", ["generation": preview.generation, "moves": moves])
            try Task.checkCancellation()
            cached = nil
            owner.refreshImported()
            let details = preview.moves.filter { selected.contains($0.id) }.map(\.label)
            lines.append(Line(text: "已应用分类 · \(moves.count) 篇", details: details))
        }
    }
}
#endif
