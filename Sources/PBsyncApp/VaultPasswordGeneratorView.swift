// 首页和账号编辑器共用生成器。只有显式确认才能填入账号草稿。
import SwiftUI

@MainActor struct VaultPasswordGeneratorView: View {
    #if os(macOS)
    let copyToClipboard: (String) -> Bool
    @State private var copyFailed = false
    #else
    var fill: ((String) -> Void)? = nil
    #endif
    @Environment(\.dismiss) private var dismiss
    @Environment(\.scenePhase) private var phase
    @Environment(\.dynamicTypeSize) private var typeSize
    @State private var options = VaultPasswordGenerator()
    @State private var candidate = ""
    @State private var copied = false

    var body: some View {
        panel
            .onChange(of: options, initial: true) { _, _ in regenerate() }
            .onChange(of: phase) { _, state in
                if state == .background { candidate = ""; dismiss() }
            }
            .onDisappear { candidate = "" }
    }

    private var panel: some View {
        #if os(macOS)
        VStack(alignment: .leading, spacing: 20) {
            Text("密码生成器").font(.title2.bold())
            preview
            HStack {
                Text("长度").frame(width: 48, alignment: .leading)
                slider
                Text("\(options.length) 位").monospacedDigit().frame(width: 50, alignment: .trailing)
            }
            HStack {
                Text("字符").frame(width: 48, alignment: .leading)
                groupPicker
            }
            HStack {
                if copyFailed { Text("复制失败，请重试").foregroundStyle(.red) }
                Spacer()
                Button("关闭") { dismiss() }.keyboardShortcut(.cancelAction)
                Button(action: copy) {
                    Label(copied ? "已复制" : "复制密码", systemImage: copied ? "checkmark" : "doc.on.doc")
                        .frame(minWidth: 86)
                }
                .disabled(candidate.isEmpty).keyboardShortcut(.defaultAction)
            }
            .controlSize(.large)
        }
        .padding(24).frame(width: 500)
        #else
        NavigationStack {
            ScrollView {
                VStack(spacing: 22) {
                    preview
                    length
                    groupPicker
                }
                .frame(maxWidth: 480)
                .padding(20)
                .frame(maxWidth: .infinity)
            }
            .navigationTitle("密码生成器")
            .navigationBarTitleDisplayMode(.inline)
            // 长密码换行或增大字体时只滚动预览和设置，填入与复制始终在拇指可达的底栏。
            .safeAreaInset(edge: .bottom, spacing: 0) {
                MobileActions(title: fill == nil ? (copied ? "已复制" : "复制密码") : "填入密码",
                              cancelTitle: "关闭", disabled: candidate.isEmpty, cancel: { dismiss() }) {
                    guard !candidate.isEmpty, phase == .active else { return }
                    if let fill { fill(candidate); dismiss() } else { copy() }
                }
            }
        }
        .font(.subheadline)
        .presentationDetents([.height(480), .large])
        .presentationCornerRadius(18)
        .presentationDragIndicator(.visible)
        #endif
    }

    // 密码预览与字符选项同级，保持等宽预览和动态字体，不改桌面字级。
    private var valueFont: Font {
        #if os(iOS)
        .subheadline
        #else
        .body
        #endif
    }

    // 手机版减少预览和字符按钮的圆角，桌面沿用原来的尺寸。
    private var panelRadius: CGFloat {
        #if os(iOS)
        12
        #else
        16
        #endif
    }

    private var preview: some View {
        HStack(spacing: 10) {
            // 保留原始字符串，仅在视图内自动换行；进入任务切换器时不显示明文。
            Text(verbatim: candidate)
                .font(valueFont.monospaced()).multilineTextAlignment(.center)
                .fixedSize(horizontal: false, vertical: true)
                .frame(maxWidth: .infinity)
                .privacySensitive().opacity(phase == .active ? 1 : 0)
                .accessibilityLabel("生成的密码")
            Button(action: regenerate) {
                #if os(iOS)
                MobileActionIcon.reload.image.frame(width: 44, height: 44)
                    .background(refreshColor, in: Circle())
                #else
                Image(systemName: "arrow.clockwise").frame(width: 44, height: 44)
                    .background(refreshColor, in: Circle())
                #endif
            }
            #if os(macOS)
            .buttonStyle(.plain)
            .help("重新生成")
            #endif
            .accessibilityLabel("重新生成")
        }
        .padding(12).frame(minHeight: 88)
        .background(pbsyncAccent.opacity(0.1), in: RoundedRectangle(cornerRadius: panelRadius))
    }

    #if os(iOS)
    private var length: some View {
        VStack(spacing: 6) {
            HStack {
                Text("长度")
                Spacer()
                Text("\(options.length) 位").monospacedDigit()
            }
            slider
        }
    }
    #endif

    private var slider: some View {
        Slider(value: Binding(get: { Double(options.length) }, set: { options.setLength(Int($0.rounded())) }),
               in: Double(VaultPasswordGenerator.lengths.lowerBound)...Double(VaultPasswordGenerator.lengths.upperBound),
               step: 1)
            .accessibilityLabel("密码长度").accessibilityValue("\(options.length) 位")
    }

    private var groupPicker: some View {
        let columns = Array(repeating: GridItem(.flexible(), spacing: 8), count: typeSize.isAccessibilitySize ? 2 : 4)
        return LazyVGrid(columns: columns, spacing: 8) {
            ForEach(VaultPasswordGenerator.CharacterGroup.allCases, id: \.self) { group in
                let selected = options.groups.contains(group)
                Button { options.toggle(group) } label: {
                    Text(verbatim: group.rawValue)
                        .font(valueFont.weight(.medium)).frame(maxWidth: .infinity, minHeight: groupHeight)
                        .foregroundStyle(selected ? Color.white : Color.primary)
                        .background(selected ? Color(red: 0, green: 0.42, blue: 0.35) : unselectedColor,
                                    in: RoundedRectangle(cornerRadius: panelRadius))
                }
                .buttonStyle(.plain)
                .accessibilityLabel(group.label)
                .accessibilityAddTraits(selected ? .isSelected : [])
            }
        }
    }

    #if os(macOS)
    private var groupHeight: CGFloat { 34 }
    private var refreshColor: Color { Color(nsColor: .controlBackgroundColor) }
    private var unselectedColor: Color { Color.secondary.opacity(0.14) }
    #else
    private var groupHeight: CGFloat { 48 }
    private var refreshColor: Color { Color(uiColor: .secondarySystemGroupedBackground) }
    private var unselectedColor: Color { Color(uiColor: .secondarySystemFill) }
    #endif

    private func regenerate() {
        #if os(macOS)
        copyFailed = false
        #endif
        copied = false
        candidate = options.generate()
    }

    /// 沿用恢复密钥的本机剪贴板策略。macOS 只清理本次写入，iOS 使用系统过期时间。
    private func copy() {
        guard !candidate.isEmpty, phase == .active else { return }
        #if os(macOS)
        copied = copyToClipboard(candidate)
        copyFailed = !copied
        #else
        AppModel.copyLocal(candidate)
        copied = true
        #endif
    }
}

private extension VaultPasswordGenerator.CharacterGroup {
    var label: String {
        switch self {
        case .lowercase: return "小写字母"
        case .uppercase: return "大写字母"
        case .digits: return "数字"
        case .symbols: return "符号"
        }
    }
}
