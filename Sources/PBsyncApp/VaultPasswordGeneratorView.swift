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
                    Button {
                        guard !candidate.isEmpty, phase == .active else { return }
                        if let fill { fill(candidate); dismiss() } else { copy() }
                    } label: {
                        Label(fill == nil ? (copied ? "已复制" : "复制密码") : "填入密码",
                              systemImage: fill == nil ? (copied ? "checkmark" : "doc.on.doc") : "key.fill")
                            .font(.headline).frame(maxWidth: .infinity, minHeight: 40)
                    }
                    .buttonStyle(.borderedProminent)
                    .disabled(candidate.isEmpty)
                }
                .frame(maxWidth: 480)
                .padding(20)
                .frame(maxWidth: .infinity)
            }
            .navigationTitle("密码生成器")
            .navigationBarTitleDisplayMode(.inline)
            .toolbar { ToolbarItem(placement: .cancellationAction) { Button("关闭") { dismiss() } } }
        }
        .presentationDetents([.height(480), .large])
        .presentationDragIndicator(.visible)
        #endif
    }

    private var preview: some View {
        HStack(spacing: 10) {
            // 保留原始字符串，仅在视图内自动换行；进入任务切换器时不显示明文。
            Text(verbatim: candidate)
                .font(.body.monospaced()).multilineTextAlignment(.center)
                .fixedSize(horizontal: false, vertical: true)
                .frame(maxWidth: .infinity)
                .privacySensitive().opacity(phase == .active ? 1 : 0)
                .accessibilityLabel("生成的密码")
            Button(action: regenerate) {
                Image(systemName: "arrow.clockwise").frame(width: 44, height: 44)
                    .background(refreshColor, in: Circle())
            }
            #if os(macOS)
            .buttonStyle(.plain)
            .help("重新生成")
            #endif
            .accessibilityLabel("重新生成")
        }
        .padding(12).frame(minHeight: 88)
        .background(pbsyncAccent.opacity(0.1), in: RoundedRectangle(cornerRadius: 16))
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
                        .font(.body.weight(.medium)).frame(maxWidth: .infinity, minHeight: groupHeight)
                        .foregroundStyle(selected ? Color.white : Color.primary)
                        .background(selected ? Color(red: 0, green: 0.42, blue: 0.35) : unselectedColor,
                                    in: RoundedRectangle(cornerRadius: 16))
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
