// iOS 的独立附件页和账号页共用附件操作，预览和系统文件选择只在原解锁会话中生效。
#if os(iOS)
import SwiftUI
import UniformTypeIdentifiers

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
                    MobileAttachmentSection(model: model, snapshot: snapshot, needsSave: false) {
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

/// 只管理附件操作。由来源页持有清单和滚动位置，成功后通过回执更新同一条目的保存基线。
@MainActor struct MobileAttachmentSection: View {
    @ObservedObject var model: UnifiedVaultModel
    let snapshot: MobileAttachmentSnapshot
    let needsSave: Bool
    let onChange: (MobileAttachmentSnapshot) -> Void
    @State private var preview: MobileAttachmentContent?
    @State private var removal: MobileAttachmentSelection?
    @State private var picking = false
    @State private var saveNotice = false
    private var target: MobileAttachmentTarget { snapshot.target }

    var body: some View {
        let files = snapshot.files.map { MobileAttachmentContent.stored(snapshot.selection($0)) }
        MobileAttachmentGrid(model: model, files: files, needsSave: needsSave, add: {
            // 外部文件操作可能触发后台锁定，先保护未提交的账号输入。应用内预览不受影响。
            if needsSave { saveNotice = true } else { picking = true }
        }, open: { preview = $0 }, remove: { if case .stored(let selection) = $0 { removal = selection } })
        .id(snapshot.version)
        .navigationDestination(item: $preview) { file in
            MobileAttachmentPreview(model: model, selection: file, needsSave: needsSave)
        }
        .fileImporter(isPresented: $picking, allowedContentTypes: [.data]) { result in
            importFile(result, into: snapshot)
        }
        .alert("请先保存账号更改，再添加附件。", isPresented: $saveNotice) {
            Button("继续编辑", role: .cancel) {}
        }
        .alert("删除附件？", isPresented: Binding(get: { removal != nil }, set: { if !$0 { removal = nil } }),
               presenting: removal) { selection in
            Button("删除", role: .destructive) { remove(selection) }
            Button("取消", role: .cancel) {}
        } message: { selection in
            Text("将从当前条目中删除“\(selection.file.name)”。历史版本仍保留此附件。")
        }
    }

    // 选择器和删除确认期间可能发生同步。提交时仍携带用户看到的修订，避免改动同名文件。
    private func importFile(_ result: Result<URL, Error>, into current: MobileAttachmentSnapshot) {
        guard target.epoch == model.epoch else { return }
        switch result {
        case .failure(let error):
            if (error as NSError).code != NSUserCancelledError { model.report(error) }
        case .success(let url):
            guard !model.busy else {
                model.message = "正在刷新，请稍后重新选择附件。"
                return
            }
            model.run {
                guard target.epoch == model.epoch else { return }
                let bytes = try await MobileAttachmentData.read(url)
                guard target.epoch == model.epoch else { return }
                let request = try current.addRequest(name: url.lastPathComponent, data: bytes)
                try await update("attach", request)
            }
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
    @State private var picking = false
    @State private var preview: MobileAttachmentContent?

    var body: some View {
        MobileAttachmentGrid(model: model, files: files.map(MobileAttachmentContent.draft),
                             needsSave: false, add: { picking = true }, open: { preview = $0 },
                             remove: { selected in files.removeAll { $0.file.id == selected.id } })
            .navigationDestination(item: $preview) { file in
                MobileAttachmentPreview(model: model, selection: file, needsSave: false)
            }
            .fileImporter(isPresented: $picking, allowedContentTypes: [.data], allowsMultipleSelection: true) { result in
                guard model.epoch == epoch else { return }
                switch result {
                case .failure(let error):
                    if (error as NSError).code != NSUserCancelledError { model.report(error) }
                case .success(let urls):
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
                }
            }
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
    let needsSave: Bool
    @State private var reading = false
    @State private var exporting = false
    @State private var document: ExportDocument?
    @State private var failure = ""

    var body: some View {
        Button {
            if needsSave { failure = "请先保存账号更改，再下载附件。" }
            else { reading = true }
        } label: {
            if reading { ProgressView().controlSize(.small) }
            else { MobileActionIcon.download.image }
        }
        .accessibilityLabel("下载附件，" + selection.file.name)
        .disabled(reading || model.busy)
        .task(id: reading) {
            guard reading else { return }
            defer { reading = false }
            model.touch()
            do {
                let bytes = try await selection.bytes(using: model)
                document = ExportDocument(data: bytes)
                exporting = true
            } catch {
                guard !Task.isCancelled, model.epoch == selection.target.epoch else { return }
                failure = MobileVaultFeedback.message(for: error)
            }
        }
        .fileExporter(isPresented: $exporting, document: document, contentType: .data,
                      defaultFilename: selection.file.downloadName) { result in
            if case .failure(let error) = result, (error as NSError).code != NSUserCancelledError {
                failure = "保存失败，请检查目标位置后重试。"
            }
        }
        .onChange(of: exporting) { _, shown in if !shown { document = nil } }
        .onChange(of: model.epoch) { _, _ in
            exporting = false
            document = nil
        }
        .alert("无法下载附件", isPresented: Binding(get: { !failure.isEmpty }, set: { if !$0 { failure = "" } })) {
            Button("好", role: .cancel) {}
        } message: { Text(failure) }
    }
}
#endif
