// Apple 两端共用恢复密钥面板，密钥仅在创建成功或再次验证主密码后展示。
import SwiftUI
import UniformTypeIdentifiers

// 两种状态各有一个主操作。次级按钮保留完整标题，空间不足时由外层改为纵排。
private struct VaultLandingButton:ButtonStyle {
    var primary=false
    @Environment(\.isEnabled) private var enabled
    func makeBody(configuration:Configuration)->some View {
        configuration.label.fixedSize(horizontal:true,vertical:false)
            .font(primary ? .subheadline.weight(.semibold):.subheadline).padding(.horizontal,8)
            .frame(maxWidth:.infinity,minHeight:primary ? 48:44)
            .foregroundStyle(primary ? Color.white:Color.primary)
            .background(primary ? Color(red:0,green:0.42,blue:0.35):Color.clear,in:RoundedRectangle(cornerRadius:8))
            .overlay(RoundedRectangle(cornerRadius:8).stroke(primary ? Color.clear:Color.secondary.opacity(0.3)))
            .contentShape(RoundedRectangle(cornerRadius:8))
            .opacity(!enabled ? 0.5:configuration.isPressed ? 0.76:1)
    }
}

/// 两个 Apple 客户端共用的恢复密钥面板。在用户点击导出时才把文本交给系统选择器。
struct RecoveryKeyCard: View {
    var vaultName: String = ""
    let key: String
    let copy: () -> Bool
    let finish: () -> Void
    @Environment(\.colorScheme) private var scheme
    @Environment(\.scenePhase) private var phase
    @State private var exporting = false
    @State private var document: ExportDocument?
    @State private var feedback = ""

    // 手机说明和密钥共用正文大小，密钥保持等宽并允许完整换行。
    #if os(iOS)
    private let noteFont = Font.subheadline
    private let keyFont = Font.subheadline.monospaced()
    #else
    private let noteFont = Font.callout
    private let keyFont = Font.body.monospaced()
    #endif

    var body: some View {
        GeometryReader { area in
            ScrollView {
                VStack(alignment: .leading, spacing: 12) {
                    HStack(spacing: 12) {
                        Image(systemName: "lock.fill").foregroundStyle(.white).frame(width: 36, height: 36)
                            .background(pbsyncAccent, in: RoundedRectangle(cornerRadius: 12)).accessibilityHidden(true)
                        VStack(alignment: .leading) {
                            Text("保存恢复密钥").font(.headline).accessibilityAddTraits(.isHeader)
                            if !vaultName.isEmpty { Text(vaultName).font(.subheadline).foregroundStyle(.secondary) }
                        }
                    }
                    .padding(.bottom, 6)
                    Text("拿到密钥的人就能解锁保险库。保存的文件没有加密，请与保险库分开保管。").font(noteFont)
                    Text(key).font(keyFont)
                        #if os(macOS)
                        .textSelection(.enabled)
                        #endif
                        .privacySensitive().opacity(phase == .active ? 1 : 0)
                        .fixedSize(horizontal:false,vertical:true).padding(12)
                        .frame(maxWidth:.infinity,alignment:.leading).background(pbsyncAccent.opacity(0.1),in:RoundedRectangle(cornerRadius:12))
                    ViewThatFits(in:.horizontal) {
                        HStack(spacing:8) { actions }
                        VStack(spacing:8) { actions }
                    }
                    if !feedback.isEmpty { Text(feedback).font(noteFont) }
                    Button("我已保存", action:finish).buttonStyle(VaultLandingButton(primary:true))
                }
                .padding(22).frame(maxWidth: 464, alignment: .leading)
                #if os(macOS)
                .background(scheme == .dark ? Color(white: 0.13) : .white, in: RoundedRectangle(cornerRadius: 16))
                .overlay(RoundedRectangle(cornerRadius: 16).strokeBorder(.secondary.opacity(0.16)))
                .shadow(color: .black.opacity(0.05), radius: 6, y: 2)
                .padding(16).frame(maxWidth: .infinity, minHeight: area.size.height)
                #else
                .frame(maxWidth: .infinity, minHeight: area.size.height)
                #endif
            }
        }
        #if os(macOS)
        .background((scheme == .dark ? Color(white: 0.08) : Color(red: 0.957, green: 0.969, blue: 0.965)).ignoresSafeArea())
        #endif
        .fileExporter(isPresented:$exporting, document:document, contentType:.plainText,
                      defaultFilename:"PB Sync 恢复密钥.txt") { result in
            switch result {
            case .success: feedback = "文件已保存"
            case .failure(let error):
                if (error as NSError).code != NSUserCancelledError { feedback = "保存失败，请检查目标位置后重试" }
            }
        }
        .onChange(of:exporting) { _, shown in if !shown { document = nil } }
    }

    @ViewBuilder private var actions: some View {
        Button("复制") { feedback = copy() ? "已复制" : "复制失败，请重试" }.buttonStyle(VaultLandingButton())
        Button("保存到文件") {
            feedback = ""
            // 四端均导出无 BOM、无换行的 UTF-8 密钥原文。
            document = ExportDocument(data: Data(key.utf8))
            exporting = true
        }.buttonStyle(VaultLandingButton())
    }
}
