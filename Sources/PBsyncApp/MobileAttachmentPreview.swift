// 手机附件预览仅使用当前解锁会话的内存数据，不写出临时明文或启动外部应用。
import Foundation
import PBsyncCore

/// 只用最后一个扩展名选择预览器，解码失败时保留下载入口。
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

/// 使用附件页所在的导航栈，返回时不重建网格。预览失败仍可下载原文件。
@MainActor struct MobileAttachmentPreview: View {
    @ObservedObject var model: UnifiedVaultModel
    let selection: MobileAttachmentContent
    @State private var content: Content?
    @State private var failed = false

    private enum Content {
        case text(String), image(CGImage), pdf(PDFDocument)
    }

    var body: some View {
        VStack(spacing: 0) {
            if model.epoch != selection.epoch {
                Color.clear
            } else if failed {
                ContentUnavailableView("无法预览此文件", systemImage: "doc.badge.ellipsis",
                                       description: Text("请检查格式或下载后查看。"))
            } else if let content {
                switch content {
                case .text(let text):
                    if text.isEmpty { Text("空文本文件").foregroundStyle(.secondary) }
                    else { ReadOnlyText(value: text) }
                case .pdf(let document):
                    PDFPages(document: document)
                case .image(let image):
                    PreviewPhoto(image: image, name: selection.file.name)
                }
            } else {
                ProgressView("正在读取附件…")
            }
        }
        .frame(maxWidth: .infinity, maxHeight: .infinity)
        .modifier(MobileAttachmentHeader(title: selection.file.displayName))
        .toolbar {
            if case .stored(let stored) = selection {
                ToolbarItem(placement: .topBarTrailing) {
                    MobileAttachmentDownload(model: model, selection: stored)
                }
            }
        }
        .task(id: selection) { await load() }
        // 全屏保存框也可能触发消失事件。保留原渲染视图，返回时继续当前页码、缩放和滚动位置。
        .onDisappear { if model.attachmentPicker.id == nil { content = nil } }
        .onChange(of: model.epoch) { _, _ in content = nil }
    }

    private func load() async {
        guard content == nil, model.epoch == selection.epoch, let kind = selection.file.kind else { return }
        failed = false
        model.touch()
        do {
            let bytes = try await selection.bytes(using: model)
            let result = try await Self.decode(bytes, kind: kind)
            guard !Task.isCancelled, model.epoch == selection.epoch else { return }
            content = result
        } catch {
            guard !Task.isCancelled, model.epoch == selection.epoch else { return }
            failed = true
        }
    }

    /// 解码不占用主线程。PDF 交由系统按页显示，图片限制最长边以控制内存。
    private nonisolated static func decode(_ bytes: Data, kind: MobileAttachmentKind) async throws -> Content {
        try Task.checkCancellation()
        switch kind {
        case .text:
            return .text(try MobileAttachmentKind.decodeText(bytes))
        case .pdf:
            guard let pdf = PDFDocument(data: bytes), !pdf.isLocked, pdf.pageCount > 0 else { throw PBError.damaged }
            return .pdf(pdf)
        case .image:
            return .image(try await MobileAttachmentImage.decode(bytes, edge: 2560))
        }
    }
}

/// 缩略图与预览共用按需降采样，直接从内存数据读取首帧并校正方向。
enum MobileAttachmentImage {
    static func decode(_ bytes: Data, edge: Int) async throws -> CGImage {
        try Task.checkCancellation()
        let options: [CFString: Any] = [
            kCGImageSourceCreateThumbnailFromImageAlways: true,
            kCGImageSourceCreateThumbnailWithTransform: true,
            kCGImageSourceThumbnailMaxPixelSize: edge,
            kCGImageSourceShouldCacheImmediately: true
        ]
        guard let source = CGImageSourceCreateWithData(bytes as CFData, nil),
              let image = CGImageSourceCreateThumbnailAtIndex(source, 0, options as CFDictionary)
        else { throw PBError.damaged }
        return image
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
