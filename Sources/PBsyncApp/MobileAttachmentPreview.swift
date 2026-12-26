// 手机附件预览仅使用当前解锁会话的内存数据，不写出临时明文或启动外部应用。
import Foundation
import PBsyncCore

/// 只用最后一个扩展名选择预览器，解码失败时保留原有的导出入口。
enum MobileAttachmentKind {
    case image, pdf, text

    init?(name: String) {
        switch (name as NSString).pathExtension.lowercased() {
        case "png", "jpg", "jpeg", "gif", "webp", "bmp", "heic", "heif", "avif", "tif", "tiff": self = .image
        case "pdf": self = .pdf
        case "txt": self = .text
        default: return nil
        }
    }

    /// 去掉编码标记，正文按纯文本展示。含空字符的二进制内容不能作为文本打开。
    static func decodeText(_ data: Data) throws -> String {
        let value: String?
        if data.starts(with: [0xfe, 0xff]) || data.starts(with: [0xff, 0xfe]) {
            value = String(data: data, encoding: .utf16)
        } else if data.starts(with: [0xef, 0xbb, 0xbf]) {
            value = String(data: data.dropFirst(3), encoding: .utf8)
        } else {
            value = String(data: data, encoding: .utf8)
        }
        guard let value, !value.utf8.contains(0) else { throw PBError.damaged }
        return value
    }
}

#if os(iOS)
import SwiftUI
import PDFKit
import ImageIO

/// 标识与版本来自同一个编辑快照，预览不改变草稿，也不进入系统文件选择流程。
struct MobilePreviewRequest: Identifiable {
    let id, name, item, version: String
    let kind: MobileAttachmentKind
    let books: Bool
    let epoch: UUID
}

@MainActor struct MobileAttachmentPreview: View {
    @ObservedObject var model: UnifiedVaultModel
    let request: MobilePreviewRequest
    @Environment(\.dismiss) private var dismiss
    @State private var content: Content?
    @State private var errorText = ""

    private enum Content {
        case text(String), image(CGImage), pdf(PDFDocument)
    }

    var body: some View {
        NavigationStack {
            Group {
                if model.epoch != request.epoch {
                    Color.clear
                } else if !errorText.isEmpty {
                    ContentUnavailableView(errorText, systemImage: "doc.badge.ellipsis")
                } else if let content {
                    switch content {
                    case .text(let text):
                        if text.isEmpty { Text("空文本文件").foregroundStyle(.secondary) }
                        else { ReadOnlyText(value: text) }
                    case .pdf(let document):
                        PDFPages(document: document)
                    case .image(let image):
                        PreviewPhoto(image: image, name: request.name)
                    }
                } else {
                    ProgressView("正在读取附件…")
                }
            }
            .navigationTitle(request.name)
            .navigationBarTitleDisplayMode(.inline)
            .toolbar { ToolbarItem(placement: .confirmationAction) { Button("关闭") { dismiss() } } }
            .privacySensitive()
        }
        .task { await load() }
        .onChange(of: model.epoch) { _, _ in content = nil; dismiss() }
        .onDisappear { content = nil }
    }

    private func load() async {
        guard model.epoch == request.epoch else { return }
        model.touch()
        do {
            let response = try await model.call("attachment", [
                "books": request.books, "id": request.item, "expected": request.version, "attachment": request.id
            ])
            let result = try await Self.decode(response, kind: request.kind)
            // 原生调用和解码都可能晚于关闭或锁定，旧结果不能进入新会话。
            guard !Task.isCancelled, model.epoch == request.epoch else { return }
            content = result
        } catch {
            guard !Task.isCancelled, model.epoch == request.epoch else { return }
            errorText = "无法预览，请重新打开附件或导出后查看。"
        }
    }

    /// 在后台解开桥接数据和图片，图片按显示尺寸降采样，PDF 由系统按页显示。
    private nonisolated static func decode(_ response: Data, kind: MobileAttachmentKind) async throws -> Content {
        try Task.checkCancellation()
        let encoded = try JSONDecoder().decode(String.self, from: response)
        guard let bytes = Data(base64Encoded: encoded), bytes.count <= 10 * 1024 * 1024 else { throw PBError.damaged }
        switch kind {
        case .text:
            return .text(try MobileAttachmentKind.decodeText(bytes))
        case .pdf:
            guard let pdf = PDFDocument(data: bytes), !pdf.isLocked, pdf.pageCount > 0 else { throw PBError.damaged }
            return .pdf(pdf)
        case .image:
            let options: [CFString: Any] = [
                kCGImageSourceCreateThumbnailFromImageAlways: true,
                kCGImageSourceCreateThumbnailWithTransform: true,
                kCGImageSourceThumbnailMaxPixelSize: 2560,
                kCGImageSourceShouldCacheImmediately: true
            ]
            guard let source = CGImageSourceCreateWithData(bytes as CFData, nil),
                  let image = CGImageSourceCreateThumbnailAtIndex(source, 0, options as CFDictionary)
            else { throw PBError.damaged }
            return .image(image)
        }
    }
}

/// 原生视图负责缩放、滚动和分页，不传入文件路径或外部 URL。
private struct PDFPages: UIViewRepresentable {
    let document: PDFDocument

    func makeUIView(context: Context) -> PDFView {
        let view = PDFView()
        view.displayMode = .singlePageContinuous
        view.displayDirection = .vertical
        view.autoScales = true
        view.document = document
        return view
    }
    func updateUIView(_ view: PDFView, context: Context) {}
    static func dismantleUIView(_ view: PDFView, coordinator: ()) { view.document = nil }
}

private struct ReadOnlyText: UIViewRepresentable {
    let value: String

    func makeUIView(context: Context) -> UITextView {
        let view = UITextView()
        view.isEditable = false
        view.isSelectable = false
        view.font = .preferredFont(forTextStyle: .body)
        view.adjustsFontForContentSizeCategory = true
        view.textContainerInset = UIEdgeInsets(top: 16, left: 12, bottom: 16, right: 12)
        view.text = value
        return view
    }
    func updateUIView(_ view: UITextView, context: Context) {}
    static func dismantleUIView(_ view: UITextView, coordinator: ()) { view.text = nil }
}

private struct PreviewPhoto: View {
    let image: CGImage
    let name: String
    @State private var zoom: CGFloat = 1
    @GestureState private var pinch: CGFloat = 1

    var body: some View {
        GeometryReader { area in
            let scale = min(6, max(1, zoom * pinch))
            ScrollView([.horizontal, .vertical]) {
                Image(decorative: image, scale: 1)
                    .resizable().scaledToFit()
                    .frame(width: area.size.width * scale, height: area.size.height * scale)
                    .accessibilityLabel(name)
            }
            .defaultScrollAnchor(.center)
            .simultaneousGesture(MagnifyGesture()
                .updating($pinch) { value, state, _ in state = value.magnification }
                .onEnded { value in zoom = min(6, max(1, zoom * value.magnification)) })
            .onTapGesture(count: 2) { zoom = zoom > 1 ? 1 : 2.5 }
        }
    }
}
#endif
