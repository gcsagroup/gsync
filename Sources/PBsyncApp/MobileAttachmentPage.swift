// iOS 独立附件页负责当前修订的展示、增删和系统文件选择，导航和预览共用现有解锁会话。
#if os(iOS)
import SwiftUI
import UniformTypeIdentifiers

/// 页面只接收稳定的条目标识。编辑和同步可能已更新条目，进入时重新读取一次详情。
@MainActor struct MobileAttachmentPage: View {
    @ObservedObject var model: UnifiedVaultModel
    let target: MobileAttachmentTarget
    @State private var snapshot: MobileAttachmentSnapshot?
    @State private var preview: MobileAttachmentSelection?
    @State private var removal: MobileAttachmentSelection?
    @State private var picking = false
    @State private var failure = ""

    var body: some View {
        VStack(spacing: 0) {
            if model.epoch != target.epoch {
                Color.clear
            } else if let snapshot {
                ScrollView {
                    MobileAttachmentGrid(model: model, snapshot: snapshot, add: { picking = true },
                                         open: { preview = $0 }, remove: { removal = $0 })
                        .id(snapshot.version)
                }
                .background(Color(uiColor: .systemBackground).overlay(pbsyncAccent.opacity(0.04)))
                .disabled(model.busy)
                .fileImporter(isPresented: $picking, allowedContentTypes: [.data]) { result in
                    importFile(result, into: snapshot)
                }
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
        .navigationDestination(item: $preview) { file in
            MobileAttachmentPreview(model: model, selection: file)
        }
        .task { await load() }
        .alert("删除附件？", isPresented: Binding(get: { removal != nil }, set: { if !$0 { removal = nil } }),
               presenting: removal) { selection in
            Button("删除", role: .destructive) { remove(selection) }
            Button("取消", role: .cancel) {}
        } message: { selection in
            Text("将从当前条目中删除“\(selection.file.name)”。历史版本仍保留此附件。")
        }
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
        snapshot = try MobileAttachmentSnapshot(response: data, target: target)
        try await model.load()
    }
}

/// 保留系统返回手势，单行标题从中间省略，长文件名仍可看到扩展名。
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
    var inToolbar = false
    @State private var reading = false
    @State private var exporting = false
    @State private var document: ExportDocument?
    @State private var failure = ""

    var body: some View {
        Button { reading = true } label: {
            Group {
                if reading { ProgressView().controlSize(.small) }
                else { MobileActionIcon.download.image.foregroundStyle(pbsyncAccent) }
            }
            .frame(minWidth: 44, maxWidth: inToolbar ? 44 : .infinity, minHeight: inToolbar ? 44 : 48)
            .contentShape(Rectangle())
        }
        .buttonStyle(.plain)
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
