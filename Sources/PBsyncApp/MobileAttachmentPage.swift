// iOS 的独立附件页和账号页共用附件操作，预览和系统文件选择只在原解锁会话中生效。
#if os(iOS)
import SwiftUI
import UniformTypeIdentifiers
import PBsyncCore

/// 页面只接收稳定的条目标识。编辑和同步可能已更新条目，进入时重新读取一次详情。
@MainActor struct MobileAttachmentPage: View {
    @ObservedObject var model: UnifiedVaultModel
    let target: MobileAttachmentTarget
    @State private var snapshot: MobileAttachmentSnapshot?
    @State private var failure = ""

    var body: some View {
        VStack(spacing: 0) {
            if model.epoch != target.epoch {
                Color.clear
            } else if let snapshot {
                ScrollView {
                    MobileAttachmentSection(model: model, snapshot: snapshot) {
                        self.snapshot = $0
                    }
                }
                .background(Color(uiColor: .systemBackground).overlay(pbsyncAccent.opacity(0.04)))
                .disabled(model.busy)
                .safeAreaInset(edge: .bottom) {
                    if !model.message.isEmpty {
                        Text(model.message).font(.callout).padding().frame(maxWidth: .infinity).background(.bar)
                    }
                }
            } else if !failure.isEmpty {
                ContentUnavailableView(failure, systemImage: "paperclip")
            } else {
                ProgressView("正在读取附件…")
            }
        }
        .frame(maxWidth: .infinity, maxHeight: .infinity)
        .modifier(MobileAttachmentHeader(title: "附件"))
        .task { await load() }
    }

    private func load() async {
        guard snapshot == nil, target.epoch == model.epoch else { return }
        model.touch()
        model.message = ""
        failure = ""
        do {
            let data = try await model.call("detail", ["books": target.books, "id": target.item])
            guard !Task.isCancelled, target.epoch == model.epoch else { return }
            snapshot = try MobileAttachmentSnapshot(response: data, target: target)
        } catch {
            guard !Task.isCancelled, target.epoch == model.epoch else { return }
            failure = MobileVaultFeedback.message(for: error)
        }
    }

}

/// 新账号和已有条目共用系统导入面板。只有原操作能接收 URL，取消时只结束当前选择。
@MainActor private struct AttachmentImporter: ViewModifier {
    let model: UnifiedVaultModel
    @Binding var dialog: MobileAttachmentDialog
    let multiple: Bool
    let accept: ([URL]) -> Void

    func body(content: Content) -> some View {
        content.fileImporter(isPresented: $dialog.isPresented, allowedContentTypes: [.data],
                             allowsMultipleSelection: multiple) { result in
            dialog.finish(using: model) {
                switch result {
                case .failure(let error):
                    if (error as NSError).code != NSUserCancelledError { model.report(error) }
                case .success(let urls):
                    if !urls.isEmpty { accept(urls) }
                }
            }
        } onCancellation: {
            dialog.finish(using: model)
        }
    }
}

/// 只管理附件操作。由来源页持有清单和滚动位置，成功后通过回执更新同一条目的保存基线。
@MainActor struct MobileAttachmentSection: View {
    @ObservedObject var model: UnifiedVaultModel
    let snapshot: MobileAttachmentSnapshot
    let onChange: (MobileAttachmentSnapshot) -> Void
    @State private var preview: MobileAttachmentContent?
    @State private var removal: MobileAttachmentSelection?
    @State private var dialog = MobileAttachmentDialog()
    private var target: MobileAttachmentTarget { snapshot.target }

    var body: some View {
        let files = snapshot.files.map { MobileAttachmentContent.stored(snapshot.selection($0)) }
        MobileAttachmentGrid(model: model, files: files, add: {
            dialog.present(using: model, epoch: target.epoch)
        }, open: { preview = $0 }, remove: { if case .stored(let selection) = $0 { removal = selection } })
        .id(snapshot.version)
        .navigationDestination(item: $preview) { file in
            MobileAttachmentPreview(model: model, selection: file)
        }
        .modifier(AttachmentImporter(model: model, dialog: $dialog, multiple: false) { urls in
            if let url = urls.first { importFile(url, into: snapshot) }
        })
        .alert("删除附件？", isPresented: Binding(get: { removal != nil }, set: { if !$0 { removal = nil } }),
               presenting: removal) { selection in
            Button("删除", role: .destructive) { remove(selection) }
            Button("取消", role: .cancel) {}
        } message: { selection in
            Text("将从当前条目中删除“\(selection.file.name)”。历史版本仍保留此附件。")
        }
    }

    // 选择器和删除确认期间可能发生同步。提交时仍携带用户看到的修订，避免改动同名文件。
    private func importFile(_ url: URL, into current: MobileAttachmentSnapshot) {
        model.run {
            guard current.target.epoch == model.epoch else { return }
            let bytes = try await MobileAttachmentData.read(url)
            guard current.target.epoch == model.epoch else { return }
            let request = try current.addRequest(name: url.lastPathComponent, data: bytes)
            try await update("attach", request)
        }
    }

    private func remove(_ selection: MobileAttachmentSelection) {
        guard target.epoch == model.epoch else { return }
        guard !model.busy else {
            model.message = "正在刷新，请稍后重试。"
            return
        }
        model.run { try await update("removeAttachment", selection.request) }
    }

    /// 成功后直接采纳回执中的附件及新版本，下一次操作不会继续提交旧版本。
    private func update(_ action: String, _ request: [String: Any]) async throws {
        guard target.epoch == model.epoch else { return }
        let data = try await model.call(action, request)
        onChange(try MobileAttachmentSnapshot(response: data, target: target))
        try await model.load()
    }
}

/// 未保存账号的文件只进入草稿。取消选择、放弃编辑或移除卡片均不修改源文件和保险库。
@MainActor struct MobileDraftAttachments: View {
    @ObservedObject var model: UnifiedVaultModel
    let epoch: UUID
    @Binding var files: [MobileDraftFile]
    @State private var dialog = MobileAttachmentDialog()
    @State private var preview: MobileAttachmentContent?

    var body: some View {
        MobileAttachmentGrid(model: model, files: files.map(MobileAttachmentContent.draft),
                             add: { dialog.present(using: model, epoch: epoch) }, open: { preview = $0 },
                             remove: { selected in files.removeAll { $0.file.id == selected.id } })
            .navigationDestination(item: $preview) { file in
                MobileAttachmentPreview(model: model, selection: file)
            }
            .modifier(AttachmentImporter(model: model, dialog: $dialog, multiple: true) { urls in
                model.run {
                    guard files.count + urls.count <= 100 else { throw PBError.invalid("附件不存在或数量已达上限。") }
                    var additions: [MobileDraftFile] = []
                    for url in urls {
                        guard epoch == model.epoch else { return }
                        additions.append(try await MobileDraftFile(url: url, epoch: epoch))
                    }
                    guard epoch == model.epoch else { return }
                    files.append(contentsOf: additions)
                }
            })
    }
}

/// 保留系统返回手势，单行标题从中间省略，长文件名仍可看到首尾。
struct MobileAttachmentHeader: ViewModifier {
    let title: String

    func body(content: Content) -> some View {
        content
            .navigationTitle("")
            .navigationBarTitleDisplayMode(.inline)
            .toolbarRole(.editor)
            .toolbar(.visible, for: .navigationBar)
            .toolbar {
                ToolbarItem(placement: .topBarLeading) {
                    Text(verbatim: title).font(.headline).lineLimit(1).truncationMode(.middle)
                        .accessibilityAddTraits(.isHeader)
                }
            }
            .privacySensitive()
    }
}

/// 卡片和预览共用下载流程。只在用户主动选择下载时将原文件交给系统保存框。
@MainActor struct MobileAttachmentDownload: View {
    @ObservedObject var model: UnifiedVaultModel
    let selection: MobileAttachmentSelection
    @State private var reading = false
    @State private var dialog = MobileAttachmentDialog()
    @State private var document: ExportDocument?
    @State private var failure = ""

    var body: some View {
        Button {
            reading = true
        } label: {
            if reading { ProgressView().controlSize(.small) }
            else { MobileActionIcon.download.image }
        }
        .accessibilityLabel("下载附件，" + selection.file.name)
        .disabled(reading || model.busy || dialog.isPresented)
        .task(id: reading) {
            guard reading else { return }
            defer { reading = false }
            model.touch()
            do {
                let bytes = try await selection.bytes(using: model)
                document = ExportDocument(data: bytes)
                // 读取成功才开始计时，避免把下载前的网络等待误当成系统选择操作。
                if !dialog.present(using: model, epoch: selection.target.epoch) {
                    document = nil
                    failure = "暂时无法打开保存位置，请稍后重试。"
                }
            } catch {
                guard !Task.isCancelled, model.epoch == selection.target.epoch else { return }
                failure = MobileVaultFeedback.message(for: error)
            }
        }
        .fileExporter(isPresented: $dialog.isPresented, document: document, contentTypes: [.data],
                      defaultFilename: selection.file.downloadName) { result in
            document = nil
            dialog.finish(using: model) {
                if case .failure(let error) = result, (error as NSError).code != NSUserCancelledError {
                    failure = "保存失败，请检查目标位置后重试。"
                }
            }
        } onCancellation: {
            document = nil
            dialog.finish(using: model)
        }
        .onChange(of: model.epoch) { _, _ in
            dialog = MobileAttachmentDialog()
            document = nil
        }
        .alert("无法下载附件", isPresented: Binding(get: { !failure.isEmpty }, set: { if !$0 { failure = "" } })) {
            Button("好", role: .cancel) {}
        } message: { Text(failure) }
    }
}
#endif
