// iOS 的附件网格按可用宽度排布，独立管理当前修订的缩略图，文件操作交由页面处理。
#if os(iOS)
import SwiftUI

@MainActor struct MobileAttachmentGrid: View {
    let model: UnifiedVaultModel
    let files: [MobileAttachmentContent]
    let needsSave: Bool
    let add: () -> Void
    let open: (MobileAttachmentContent) -> Void
    let remove: (MobileAttachmentContent) -> Void
    @ScaledMetric(relativeTo: .subheadline) private var minimumWidth: CGFloat = 144
    @ScaledMetric(relativeTo: .subheadline) private var textHeight: CGFloat = 44
    @State private var visible = Set<String>()
    @State private var attempted = Set<String>()
    @State private var thumbnails: [String: CGImage] = [:]

    var body: some View {
        let next = files.first { visible.contains($0.id) && !attempted.contains($0.id) }
        LazyVGrid(columns: [GridItem(.adaptive(minimum: minimumWidth), spacing: 12)], spacing: 12) {
            ForEach(files) { content in
                card(content)
                    .onAppear { if content.file.kind == .image { visible.insert(content.id) } }
                    .onDisappear { visible.remove(content.id) }
            }
            Button(action: add) {
                VStack(spacing: 10) {
                    MobileActionIcon.add.image.frame(width: 48, height: 48)
                        .background(pbsyncAccent.opacity(0.09), in: Circle())
                    Text("添加附件").font(.subheadline.weight(.medium))
                }
                .foregroundStyle(pbsyncAccent)
                .frame(maxWidth: .infinity).frame(minHeight: 140 + textHeight)
                .background(pbsyncAccent.opacity(0.04), in: tile)
                .overlay(tile.strokeBorder(pbsyncAccent.opacity(0.18)))
                .contentShape(tile)
            }
            .buttonStyle(.plain)
        }
        .padding(16)
        .task(id: next?.id) {
            if let next { await thumbnail(next) }
        }
    }

    private var tile: RoundedRectangle { RoundedRectangle(cornerRadius: 16, style: .continuous) }

    // 图片、名称与大小共用一个热区。草稿尚无库内下载目标，只展示移除操作。
    private func card(_ selection: MobileAttachmentContent) -> some View {
        let file = selection.file
        return VStack(spacing: 0) {
            if file.kind != nil {
                Button { open(selection) } label: { details(file) }
                    .buttonStyle(.plain)
                    .accessibilityHint("打开附件预览")
            } else {
                details(file)
            }
            HStack(spacing: 12) {
                if case .stored(let stored) = selection {
                    MobileAttachmentDownload(model: model, selection: stored, needsSave: needsSave)
                }
                Button(role: .destructive) {
                    if case .draft = selection {
                        thumbnails.removeValue(forKey: selection.id)
                        attempted.remove(selection.id)
                    }
                    remove(selection)
                } label: {
                    MobileActionIcon.trash.image
                }
                .accessibilityLabel("移除附件，" + file.name)
            }
            .buttonStyle(CardActionStyle())
            .padding(.bottom, 4)
        }
        .background(Color(uiColor: .secondarySystemGroupedBackground), in: tile)
        .overlay(tile.strokeBorder(pbsyncAccent.opacity(0.16)))
    }

    private func details(_ file: MobileAttachmentFile) -> some View {
        VStack(spacing: 6) {
            Group {
                if let thumbnail = thumbnails[file.id] {
                    Image(decorative: thumbnail, scale: 1).resizable().scaledToFit()
                        .clipShape(RoundedRectangle(cornerRadius: 7))
                } else {
                    DocumentMark(badge: file.badge)
                }
            }
            .frame(width: 68, height: 68)
            .accessibilityHidden(true)
            VStack(spacing: 2) {
                Text(verbatim: file.displayName).font(.subheadline.weight(.medium)).lineLimit(1)
                    .truncationMode(.middle).accessibilityLabel(file.name)
                Text(Int64(file.remoteSize ?? 0), format: .byteCount(style: .file, spellsOutZero: false))
                    .font(.footnote).foregroundStyle(.secondary).lineLimit(1)
            }
            .frame(minHeight: textHeight)
        }
        .padding(.horizontal, 10).padding(.top, 11).padding(.bottom, 3)
        .frame(maxWidth: .infinity)
        .contentShape(Rectangle())
        .accessibilityElement(children: .combine)
    }

    /// 远端库一次只取一张可见图片。失败时保留类型图标，取消时允许返回后重试。
    private func thumbnail(_ file: MobileAttachmentContent) async {
        do {
            let bytes = try await file.bytes(using: model)
            let image = try await MobileAttachmentImage.decode(bytes, edge: 216)
            guard !Task.isCancelled, model.epoch == file.epoch else { return }
            thumbnails[file.id] = image
        } catch {
            guard !Task.isCancelled, model.epoch == file.epoch else { return }
        }
        attempted.insert(file.id)
    }
}

/// 仅卡片操作使用浅色底，保留 48 点触控高度。预览页的下载沿用系统工具栏样式。
private struct CardActionStyle: ButtonStyle {
    func makeBody(configuration: Configuration) -> some View {
        let color = configuration.role == .destructive ? Color.red : pbsyncAccent
        return configuration.label
            .foregroundStyle(color)
            .frame(width: 56, height: 36)
            .background(color.opacity(configuration.isPressed ? 0.17 : 0.08), in: RoundedRectangle(cornerRadius: 11))
            .frame(height: 48)
            .contentShape(Rectangle())
    }
}

/// 与 Android 的 AttachmentFileIcon 保持相同的折角、行距、类型标签和颜色。
private struct DocumentMark: View {
    let badge: String

    private var tint: Color {
        switch badge {
        case "PDF": return Color(red: 0.81, green: 0.25, blue: 0.22)
        case "TXT": return Color(red: 0.20, green: 0.41, blue: 0.71)
        case "ZIP", "RAR", "7Z": return Color(red: 0.60, green: 0.38, blue: 0.11)
        default: return Color(red: 0.29, green: 0.38, blue: 0.37)
        }
    }

    var body: some View {
        ZStack(alignment: .topLeading) {
            Path { paper in
                paper.move(to: CGPoint(x: 18, y: 3))
                paper.addLine(to: CGPoint(x: 40, y: 3))
                paper.addLine(to: CGPoint(x: 55, y: 18))
                paper.addLine(to: CGPoint(x: 55, y: 55))
                paper.addQuadCurve(to: CGPoint(x: 49, y: 61), control: CGPoint(x: 55, y: 61))
                paper.addLine(to: CGPoint(x: 18, y: 61))
                paper.addQuadCurve(to: CGPoint(x: 12, y: 55), control: CGPoint(x: 12, y: 61))
                paper.addLine(to: CGPoint(x: 12, y: 9))
                paper.addQuadCurve(to: CGPoint(x: 18, y: 3), control: CGPoint(x: 12, y: 3))
                paper.closeSubpath()
            }.fill(tint.opacity(0.14))
            Path { fold in
                fold.move(to: CGPoint(x: 40, y: 3))
                fold.addLine(to: CGPoint(x: 40, y: 14))
                fold.addQuadCurve(to: CGPoint(x: 44, y: 18), control: CGPoint(x: 40, y: 18))
                fold.addLine(to: CGPoint(x: 55, y: 18))
                fold.closeSubpath()
            }.fill(tint.opacity(0.47))
            Capsule().fill(tint.opacity(0.47)).frame(width: 25, height: 3).offset(x: 20, y: 22)
            Capsule().fill(tint.opacity(0.47)).frame(width: 17, height: 3).offset(x: 20, y: 29)
            Text(verbatim: badge).font(.system(size: 13, weight: .bold)).foregroundStyle(.white)
                .lineLimit(1).minimumScaleFactor(0.6).padding(.horizontal, 3).frame(width: 43, height: 19)
                .background(tint, in: RoundedRectangle(cornerRadius: 4)).offset(x: 6, y: 36)
        }
        .frame(width: 64, height: 64)
    }
}
#endif
