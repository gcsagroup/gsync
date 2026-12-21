// 设置和快速切换共享同一选择页。编辑期间只修改草稿，返回不保存，关闭时释放密钥和请求。
#if os(iOS)
import SwiftUI
import PBsyncCore

@MainActor struct MobileAssistantSettings: View {
    @ObservedObject var assistant: MobileAssistant
    let switchOnly: Bool
    @State private var draft: AssistantConfig
    @State private var picking: Bool
    @State private var visible = false
    @State private var errorText = ""

    init(assistant: MobileAssistant, switchOnly: Bool) {
        self.assistant = assistant
        self.switchOnly = switchOnly
        _draft = State(initialValue: assistant.config)
        _picking = State(initialValue: switchOnly)
    }

    var body: some View {
        VStack(alignment: .leading, spacing: 0) {
            Text(picking ? "选择模型" : "模型设置").font(.headline).padding(20)
            if !errorText.isEmpty { Text(errorText).foregroundStyle(.red).padding(.horizontal, 20) }
            if picking {
                AssistantModelPicker(source: draft, switchOnly: switchOnly, cancel: {
                    if switchOnly { assistant.dismiss() }
                    else { errorText = ""; picking = false }
                }, choose: { id in
                    draft.model = id
                    if switchOnly { save() } else { picking = false }
                })
            } else {
                form
                MobileActions(title: "保存设置", cancel: assistant.dismiss, submit: save)
            }
        }
        .font(.subheadline)
        .tint(pbsyncAccent)
        .presentationContentInteraction(.scrolls)
        .presentationCornerRadius(18)
        .presentationDragIndicator(.visible)
    }

    private func save() {
        draft.key = draft.key.trimmingCharacters(in: .whitespacesAndNewlines)
        do { try assistant.save(draft) }
        catch { errorText = error.localizedDescription }
    }

    private var form: some View {
        ScrollView {
            VStack(alignment: .leading, spacing: 12) {
                Text("服务商").font(.footnote)
                Picker("服务商", selection: Binding(get: { draft.provider }, set: { provider in
                    if draft.provider != provider {
                        draft = AssistantConfig(provider: provider, address: provider.address)
                        visible = false
                    }
                })) {
                    ForEach(AssistantProvider.allCases, id: \.self) { Text($0.rawValue).tag($0) }
                }.pickerStyle(.menu).assistantField()
                Text("API 地址").font(.footnote)
                HStack {
                    TextField("API 地址", text: Binding(get: { draft.address }, set: { draft.setAddress($0) }))
                        .keyboardType(.URL)
                    Menu {
                        #if DEBUG
                        if draft.provider == .ollama {
                            Button("http://127.0.0.1:11434") { draft.setAddress("http://127.0.0.1:11434") }
                        }
                        #endif
                        Button(draft.provider.address) { draft.setAddress(draft.provider.address) }
                    } label: { Image(systemName: "chevron.down").frame(width: 44, height: 44) }
                    .accessibilityLabel("使用默认地址")
                }.assistantField()
                Text("API 密钥").font(.footnote)
                HStack {
                    if visible { TextField("API 密钥", text: $draft.key) }
                    else { SecureField("API 密钥", text: $draft.key) }
                    Button { visible.toggle() } label: {
                        Image(systemName: visible ? "eye.slash" : "eye").frame(width: 44, height: 44)
                    }.accessibilityLabel(visible ? "隐藏密钥" : "显示密钥")
                }.assistantField()
                Text("模型").font(.footnote)
                Button {
                    visible = false
                    errorText = ""
                    picking = true
                } label: {
                    HStack {
                        Text(draft.model.isEmpty ? "选择或输入模型" : AssistantConfig.label(draft.model))
                            .multilineTextAlignment(.leading)
                        Spacer()
                        Image(systemName: "chevron.right")
                    }.assistantField()
                }
            }.padding(.horizontal, 20).padding(.bottom)
        }
        .textInputAutocapitalization(.never).autocorrectionDisabled()
        .scrollDismissesKeyboard(.interactively)
    }
}

private extension View {
    func assistantField() -> some View {
        padding(.horizontal, 12).frame(maxWidth: .infinity, minHeight: 50, alignment: .leading)
            .background(pbsyncAccent.opacity(0.05), in: RoundedRectangle(cornerRadius: 12))
            .overlay(RoundedRectangle(cornerRadius: 12).stroke(pbsyncAccent.opacity(0.18)))
    }
}

/// 列表独占键盘和操作栏之间的剩余高度。搜索与按钮均在 List 之外，避免滚动手势竞争。
private struct AssistantModelPicker: View {
    let source: AssistantConfig
    let switchOnly: Bool
    let cancel: () -> Void
    let choose: (String) -> Void
    @State private var models = [String]()
    @State private var query = ""
    @State private var selected = ""
    @State private var refresh = 0
    @State private var loading = false
    @State private var failed = false
    @FocusState private var editing: Bool

    var body: some View {
        let options = AssistantOptions(models, current: source.model, query: query)
        let choice = options.choice(selected.isEmpty && query.isEmpty ? source.model : selected)
        VStack(spacing: 8) {
            HStack {
                Image(systemName: "magnifyingglass").foregroundStyle(.secondary).accessibilityHidden(true)
                TextField("搜索或输入模型 ID", text: $query).focused($editing)
                    .submitLabel(.search).onSubmit { editing = false }
                    .textInputAutocapitalization(.never).autocorrectionDisabled()
                    .onChange(of: query) { _, _ in selected = "" }
                if !query.isEmpty {
                    Button { query = "" } label: {
                        Image(systemName: "xmark.circle.fill").frame(width: 44, height: 44).contentShape(Rectangle())
                    }.accessibilityLabel("清除模型搜索")
                }
                if loading { ProgressView().frame(width: 44) }
                else if source.canList {
                    Button { refresh += 1 } label: { Image(systemName: "arrow.clockwise").frame(width: 44, height: 44) }
                        .accessibilityLabel("刷新模型")
                }
            }.assistantField().padding(.horizontal, 20)
            if !loading && query.isEmpty && source.canList && (failed || models.isEmpty) {
                Text(failed ? "获取失败，可刷新或手动输入模型 ID" : "暂无可选模型，请手动输入")
                    .font(.footnote).foregroundStyle(.secondary)
            }
            if !loading && !options.typed.isEmpty && options.rows.isEmpty {
                Text("可直接使用输入的模型 ID").font(.footnote).foregroundStyle(.secondary)
            }
            List(options.rows, id: \.self) { id in
                Button {
                    selected = id
                    editing = false
                } label: {
                    HStack {
                        VStack(alignment: .leading, spacing: 4) {
                            Text(AssistantConfig.label(id)).foregroundStyle(.primary)
                            if id != AssistantConfig.label(id) {
                                Text(id).font(.caption).foregroundStyle(.secondary)
                            }
                        }.multilineTextAlignment(.leading).fixedSize(horizontal: false, vertical: true)
                        Spacer()
                        if id == choice { Image(systemName: "checkmark") }
                    }.frame(minHeight: 48).contentShape(Rectangle())
                }.accessibilityAddTraits(id == choice ? .isSelected : [])
            }
            .listStyle(.plain).id(query).scrollDismissesKeyboard(.immediately)
            MobileActions(title: switchOnly ? "切换" : "确定", cancelTitle: switchOnly ? "取消" : "返回",
                          disabled: choice.isEmpty || loading && selected.isEmpty && !query.isEmpty,
                          cancel: cancel, submit: { choose(choice) })
        }
        .task(id: refresh) {
            guard source.canList else { return }
            loading = true
            failed = false
            do {
                let result = try await AssistantService.models(source)
                guard !Task.isCancelled else { return }
                models = result
            } catch {
                guard !Task.isCancelled else { return }
                failed = true
            }
            loading = false
        }
    }
}
#endif
