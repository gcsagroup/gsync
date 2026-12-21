// 聊天、阅读范围和写入确认。页面只维护键盘与临时勾选状态，切页不会销毁当前对话。
#if os(iOS)
import SwiftUI

struct AssistantSettingsButton: View {
    @ObservedObject var assistant: MobileAssistant

    var body: some View {
        Button("模型设置", systemImage: "gearshape") { assistant.sheet = .settings }
            .disabled(!assistant.progress.isEmpty)
    }
}

@MainActor struct MobileAssistantView: View {
    @ObservedObject var assistant: MobileAssistant
    @Binding var composing: Bool
    @FocusState private var focused: Bool
    @Environment(\.dynamicTypeSize) private var typeSize
    @State private var following = true

    var body: some View {
        VStack(spacing: 0) {
            if assistant.lines.isEmpty { welcome } else { conversation }
            composer
        }
        .tint(pbsyncAccent)
        .onChange(of: focused) { _, value in composing = value }
        .onChange(of: assistant.sheet) { _, value in if value != nil { focused = false } }
        .onDisappear { composing = false }
        .sheet(item: $assistant.sheet, onDismiss: assistant.dismiss) { sheet in
            switch sheet {
            case .settings, .models:
                MobileAssistantSettings(assistant: assistant, switchOnly: sheet == .models)
            case .selection:
                if let scope = assistant.scope {
                    AssistantChecklist(title: "选择收藏 · 最多 12 篇", items: scope.catalog.articles, label: { $0.title },
                                       selection: Set(assistant.chosen.map(\.id)), cancel: assistant.dismiss) { ids in
                        assistant.chosen = scope.catalog.articles.filter { ids.contains($0.id) }
                        assistant.dismiss()
                    }
                }
            case .preview:
                if let preview = assistant.preview {
                    AssistantChecklist(title: "整理结果", items: preview.moves, label: { $0.label },
                                       selection: [], reviewing: true, cancel: assistant.dismiss, submit: assistant.apply)
                }
            }
        }
    }

    private var welcome: some View {
        GeometryReader { bounds in
            ScrollView {
                // 按可用宽度选择基础字级，动态字体仍由系统放大，短屏只收紧间距。
                let narrow = bounds.size.width < 360
                let compact = bounds.size.height < 400 || typeSize >= .xxLarge
                let columns = Array(repeating: GridItem(.flexible(), spacing: 10), count: typeSize.isAccessibilitySize ? 1 : 2)
                VStack(spacing: compact ? 12 : 18) {
                    if !compact {
                        Image(systemName: "sparkles").font(.system(size: 32)).foregroundStyle(pbsyncAccent)
                            .frame(width: 66, height: 66).background(pbsyncAccent.opacity(0.12), in: RoundedRectangle(cornerRadius: 24))
                    }
                    Text("有什么可以帮你？")
                        .font(narrow ? .callout : .title3).fontWeight(.medium)
                    LazyVGrid(columns: columns, spacing: 10) {
                        preset("整理收藏", "folder", pbsyncAccent, "帮我整理收藏夹，按主题分类。")
                        preset("总结要点", "doc.text", .blue, "总结我收藏的文章，列出关键要点。")
                        preset("对比观点", "arrow.left.arrow.right", .purple, "对比我收藏的文章，找出相同与不同的观点。")
                        preset("阅读顺序", "list.number", .orange, "根据我的收藏推荐阅读顺序，并说明理由。")
                    }.font(narrow ? .footnote : .subheadline)
                }.padding(.horizontal, 18).padding(.vertical, compact ? 8 : 20).frame(minHeight: bounds.size.height)
            }.scrollDismissesKeyboard(.interactively)
        }
    }

    private func preset(_ title: String, _ icon: String, _ color: Color, _ question: String) -> some View {
        Button {
            focused = false
            assistant.send(question)
        } label: {
            VStack(alignment: .leading, spacing: 12) {
                Image(systemName: icon).font(.body).foregroundStyle(color)
                Text(title).fontWeight(.medium)
            }
            .padding(14).frame(maxWidth: .infinity, minHeight: 78, alignment: .leading)
            .background(color.opacity(0.08), in: RoundedRectangle(cornerRadius: 18))
        }.buttonStyle(.plain)
    }

    private var conversation: some View {
        GeometryReader { viewport in
            ScrollViewReader { scroll in
                ScrollView {
                    LazyVStack(alignment: .leading, spacing: 16) {
                        ForEach(assistant.lines) { line in bubble(line) }
                        if let scope = assistant.scope { AssistantReadingScope(assistant: assistant, scope: scope) }
                        if !assistant.progress.isEmpty {
                            HStack { ProgressView(); Text(assistant.progress).foregroundStyle(.secondary) }
                        }
                        Color.clear.frame(height: 1).id("end")
                    }.padding(.horizontal, 18)
                    // 用整个消息区的底边判断位置，长对话中的末行可能尚未由 LazyVStack 创建。
                    .background {
                        GeometryReader { content in
                            Color.clear.onChange(of: content.frame(in: .named("conversation")).maxY - viewport.size.height,
                                                 initial: true) { _, distance in following = distance <= 24 }
                        }
                    }
                }
                .coordinateSpace(name: "conversation")
                .scrollDismissesKeyboard(.interactively)
                .onAppear { scroll.scrollTo("end", anchor: .bottom) }
                .onChange(of: assistant.lines.count) { _, _ in
                    if following || assistant.lines.last?.user == true { scroll.scrollTo("end", anchor: .bottom) }
                }
                .onChange(of: assistant.progress) { _, _ in
                    if following { scroll.scrollTo("end", anchor: .bottom) }
                }
                .overlay(alignment: .bottomTrailing) {
                    if !following {
                        Button { scroll.scrollTo("end", anchor: .bottom) } label: {
                            Image(systemName: "arrow.down").frame(width: 44, height: 44)
                                .background(.regularMaterial, in: Circle())
                        }.accessibilityLabel("回到最新消息").padding(12)
                    }
                }
            }
        }
    }

    private func bubble(_ line: MobileAssistant.Line) -> some View {
        VStack(alignment: .leading, spacing: 10) {
            Text(line.text).textSelection(.enabled)
            if !line.details.isEmpty {
                DisclosureGroup("查看记录") {
                    ForEach(line.details.indices, id: \.self) { index in
                        Text(line.details[index]).font(.footnote).frame(maxWidth: .infinity, alignment: .leading)
                    }
                }
            }
            if !line.moves.isEmpty {
                Button("查看整理结果") {
                    assistant.preview = line
                    assistant.sheet = .preview
                }.buttonStyle(.bordered).disabled(!assistant.progress.isEmpty)
            }
        }
        .padding(14)
        .background(line.user ? pbsyncAccent.opacity(0.12) : Color.secondary.opacity(0.07),
                    in: RoundedRectangle(cornerRadius: 18))
        .frame(maxWidth: .infinity, alignment: line.user ? .trailing : .leading)
    }

    private var composer: some View {
        let busy = !assistant.progress.isEmpty
        let id = assistant.config.model
        let empty = assistant.draft.trimmingCharacters(in: .whitespacesAndNewlines).isEmpty
        return VStack(spacing: 4) {
            TextField("输入消息…", text: $assistant.draft, axis: .vertical)
                .font(.subheadline).lineLimit(1...5).focused($focused)
                .padding(.horizontal, 10).padding(.top, 8)
            HStack {
                Button { assistant.sheet = id.isEmpty ? .settings : .models } label: {
                    HStack(spacing: 6) {
                        Text(id.isEmpty ? "选择模型" : AssistantConfig.label(id)).lineLimit(1)
                        Image(systemName: "chevron.down").font(.caption)
                    }.font(.footnote.weight(.medium)).frame(minHeight: 44)
                }.disabled(busy).padding(.leading, 10)
                Spacer()
                Button {
                    focused = false
                    if busy { assistant.cancel() } else { assistant.send(assistant.draft) }
                } label: {
                    Image(systemName: busy ? "stop.fill" : "arrow.up")
                        .foregroundStyle(.white).frame(width: 46, height: 46)
                        .background(pbsyncAccent.opacity(!busy && empty ? 0.35 : 1), in: Circle())
                }.accessibilityLabel(busy ? "停止" : "发送").disabled(assistant.applying || (!busy && empty))
            }
        }.padding(7).background(pbsyncAccent.opacity(0.05), in: RoundedRectangle(cornerRadius: 22))
            .overlay(RoundedRectangle(cornerRadius: 22).stroke(pbsyncAccent.opacity(0.18)))
            .padding(.horizontal, 16).padding(.vertical, 10)
    }
}

/// 只展示本次选中的标题和接收资料的服务，展开列表本身不触发网络请求。
private struct AssistantReadingScope: View {
    @ObservedObject var assistant: MobileAssistant
    let scope: MobileAssistant.Scope

    var body: some View {
        let all = scope.catalog.articles
        let selected = assistant.chosen
        let host = URL(string: assistant.config.address)?.host ?? assistant.config.provider.rawValue
        let directories = AssistantCatalog.classification(scope.question) ? "和候选目录名" : ""
        return VStack(alignment: .leading, spacing: 12) {
            Text("要阅读哪些收藏？").font(.subheadline.weight(.semibold))
            ScrollView(.horizontal, showsIndicators: false) {
                HStack {
                    if !scope.related.isEmpty && scope.related.count < all.count {
                        choice(scope.related.count > 12 ? "相关前 12 篇" : "相关 \(scope.related.count) 篇", scope.related)
                    }
                    choice(all.count > 12 ? "前 12 篇" : "全部 \(all.count) 篇", all)
                    Button("自选") { assistant.sheet = .selection }
                }.buttonStyle(.bordered).font(.subheadline)
            }
            DisclosureGroup("已选 \(selected.count) 篇") {
                ForEach(selected) { item in
                    Text(item.title).font(.footnote).frame(maxWidth: .infinity, alignment: .leading)
                }
            }
            Text("将向 \(host) 发送所选标题、网页正文\(directories)").font(.footnote).foregroundStyle(.secondary)
            Button("阅读 \(selected.count) 篇") { assistant.read() }
                .buttonStyle(.borderedProminent).disabled(selected.isEmpty)
        }.padding(.vertical)
    }

    private func choice(_ title: String, _ articles: [AssistantBookmark]) -> some View {
        let batch = Array(articles.prefix(12))
        return Button(title) { assistant.chosen = batch }
            .tint(assistant.chosen == batch ? pbsyncAccent : Color.secondary)
    }
}

/// 阅读范围和整理预览各自保留临时选择。整理默认全不选，不会因打开或关闭弹窗而写库。
private struct AssistantChecklist<Item: Identifiable>: View where Item.ID == String {
    let title: String
    let items: [Item]
    let label: (Item) -> String
    @State var selection: Set<String>
    var reviewing = false
    let cancel: () -> Void
    let submit: (Set<String>) -> Void

    var body: some View {
        VStack(spacing: 0) {
            HStack {
                Text(title).font(.headline)
                Spacer()
                if reviewing {
                    Button(selection.count == items.count ? "取消全选" : "全选") {
                        selection = selection.count == items.count ? [] : Set(items.map(\.id))
                    }
                }
            }.padding(20)
            List(items, id: \.id) { item in
                let checked = selection.contains(item.id)
                Button {
                    if checked { selection.remove(item.id) } else { selection.insert(item.id) }
                } label: {
                    HStack {
                        Image(systemName: checked ? "checkmark.circle.fill" : "circle")
                        Text(label(item)).foregroundStyle(.primary).multilineTextAlignment(.leading)
                    }.frame(minHeight: 44)
                }.disabled(!checked && selection.count >= 12)
            }.listStyle(.plain)
            MobileActions(title: reviewing ? "应用分类" : "确定", disabled: selection.isEmpty,
                          cancel: cancel, submit: { submit(selection) })
        }.font(.subheadline).tint(pbsyncAccent)
    }
}
#endif
