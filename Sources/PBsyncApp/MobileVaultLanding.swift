// iOS 欢迎页和解锁页共用品牌区。文件授权由父窗口处理，未验证的本地位置不创建凭据控件。
#if os(iOS)
import SwiftUI
import PBsyncCore

@MainActor struct MobileVaultLanding: View {
    @ObservedObject var model: UnifiedVaultModel
    @Binding var chosen: VaultLocation?
    let open: () -> Void
    let authorize: (VaultLocation) -> Void
    let create: () -> Void
    let connect: () -> Void

    @Environment(\.scenePhase) private var phase
    @Environment(\.colorScheme) private var scheme
    @Environment(\.dynamicTypeSize) private var typeSize
    @State private var verified: VaultLocation?
    @State private var biometricName: String?
    @State private var credential = ""
    @State private var revealed = false
    @State private var generator = false
    private enum Field { case masked, visible }
    @FocusState private var focus: Field?

    private var target: VaultLocation? { chosen ?? model.recent }
    private var accent: Color { scheme == .dark ? Color(red: 0.53, green: 0.87, blue: 0.78) : Color(red: 0, green: 0.42, blue: 0.35) }
    private var background: LinearGradient {
        // 欢迎和解锁共用整页背景，只有库选择与口令共用的输入区单独描边。
        let colors: [Color] = scheme == .dark
            ? [.black, Color(red: 0.04, green: 0.15, blue: 0.13), .black]
            : [Color(red: 0.96, green: 0.97, blue: 0.97), Color(red: 0.93, green: 0.97, blue: 0.96), .white, .white]
        return LinearGradient(colors: colors, startPoint: .top, endPoint: .bottom)
    }

    var body: some View {
        GeometryReader { area in
            let window = MobileVaultLayout(width: area.size.width)
            ScrollView {
                // 横屏、键盘与放大字体优先留给解锁按钮。输入时移除仅用于装饰的品牌区。
                let compact = area.size.height < 600 || typeSize.isAccessibilitySize
                let extra: CGFloat = compact || focus != nil || target == nil ? 0 :
                    MobileVaultLayout.unlockExtraHeight(available: area.size.height)
                VStack(spacing: compact ? 12 : 28 + extra / 8) {
                    if focus == nil { brand(compact: compact, height: area.size.height, extra: extra) }
                    switch MobileVaultDestination(target: target, verified: verified) {
                    case .welcome:
                        welcome(window)
                    case .checking:
                        ProgressView().accessibilityLabel("检查保险库位置")
                    case .unlock(let location):
                        unlockForm(location, extra: extra)
                    }
                }
                .padding(.horizontal, window.inset)
                .padding(.vertical, compact ? 12 : 24)
                .padding(.bottom, extra / 2)
                .frame(maxWidth: .infinity, minHeight: area.size.height)
            }
            .scrollDismissesKeyboard(.interactively)
        }
        .background(background.ignoresSafeArea())
        .tint(accent)
        .task(id: target) {
            clearCredential()
            verified = nil
            biometricName = nil
            guard let location = target, !location.remote else { return }
            guard await stillAvailable(location) else { return }
            verified = location
            // 只在位置变化时查询本机配置，避免每次输入都读钥匙串。实际解锁仍要通过系统验证。
            if let name = BiometricUnlock.name, let binding = try? model.deviceBinding(location),
               BiometricUnlock.configured(binding) {
                biometricName = name
            }
        }
        .sheet(isPresented: $generator) { VaultPasswordGeneratorView() }
        .onChange(of: phase) { _, state in
            if state != .active { revealed = false }
            if state == .background { clearCredential(); generator = false }
        }
    }

    /// 文件提供方可能在用户切换文件或退到后台后才返回，旧检查不得清空新位置或发布错误。
    private func stillAvailable(_ location: VaultLocation) async -> Bool {
        let epoch = model.epoch
        let missing = await location.isMissingLocalFile()
        guard !Task.isCancelled, epoch == model.epoch, model.session == nil, target == location else { return false }
        guard missing else { return true }
        clearCredential()
        verified = nil
        model.forgetMissingLocation(location)
        chosen = nil
        return false
    }

    private func clearCredential() {
        focus = nil
        revealed = false
        credential = ""
    }

    private func begin(_ action: () -> Void) {
        clearCredential()
        model.message = ""
        action()
    }

    /// 手动与生物识别解锁都可能遇到刚被移走的文件，此时先复核位置，避免短暂显示底层报错。
    private func unlock(_ location: VaultLocation, biometric: Bool = false) {
        guard !model.busy else { return }
        guard biometric || !credential.isEmpty else { focus = revealed ? .visible : .masked; return }
        let epoch = model.epoch
        let value = biometric ? "" : credential
        clearCredential()
        model.message = ""
        model.run(landingActivity: location.remote ? "正在连接 WebDAV" : "正在解锁…") {
            do {
                if biometric {
                    try await model.useBiometrics(location, enabling: false)
                } else {
                    _ = try await model.open(location, password: value, create: false)
                }
            } catch {
                guard model.epoch == epoch else { return }
                if await stillAvailable(location) { throw error }
            }
        }
    }

    private func brand(compact short: Bool, height: CGFloat, extra: CGFloat) -> some View {
        let size: CGFloat = short ? 48 : (height < 730 ? 76 : 88) + extra / 4
        let layout = short ? AnyLayout(HStackLayout(spacing: 10)) : AnyLayout(VStackLayout(spacing: 10))
        return layout {
            Image("gsync").resizable().scaledToFit().frame(width: size, height: size).accessibilityHidden(true)
            Text("Gsync").font(short ? .headline : .title2.weight(.semibold)).accessibilityAddTraits(.isHeader)
        }
    }

    private func welcome(_ window: MobileVaultLayout) -> some View {
        VStack(spacing: 16) {
            MobileVaultActions(window: window, open: { begin(open) }, create: { begin(create) }, connect: { begin(connect) })
            if let activity = model.landingActivity { Text(activity) } else { feedback }
            generatorButton
        }
        .frame(maxWidth: MobileVaultLayout.maximumWidth)
        .disabled(model.busy)
    }

    private func unlockForm(_ location: VaultLocation, extra: CGFloat) -> some View {
        VStack(spacing: 16) {
            VStack(spacing: 0) {
                locationRow(location)
                Divider().padding(.leading, 48).padding(.trailing, 14)
                credentialField(location)
            }
            .background(Color(uiColor: .secondarySystemGroupedBackground), in: RoundedRectangle(cornerRadius: 12))
            .overlay(RoundedRectangle(cornerRadius: 12).strokeBorder(focus == nil ? Color.secondary.opacity(0.25) : accent))
            Button { unlock(location) } label: {
                // 保留大字号下的原按钮高度，读屏只报告一次当前操作。
                Text("解锁").font(.subheadline.weight(.semibold)).opacity(model.landingActivity == nil ? 1 : 0)
                    .frame(maxWidth: .infinity, minHeight: 52)
                    .foregroundStyle(.white).background(Color(red: 0, green: 0.42, blue: 0.35), in: RoundedRectangle(cornerRadius: 12))
                    .overlay {
                        if model.landingActivity != nil {
                            ProgressView().progressViewStyle(.circular).tint(.white).accessibilityHidden(true)
                        }
                    }
                    .accessibilityLabel(Text(model.landingActivity ?? "解锁"))
            }
            .buttonStyle(.plain)
            if !location.remote, let name = biometricName {
                Button("使用 \(name) 解锁") { unlock(location, biometric: true) }
                    .frame(minHeight: 44)
            }
            feedback
            MobileUnlockActions(create: { begin(create) }, connect: { begin(connect) }, generate: showGenerator)
                .padding(.top, focus == nil ? 8 + extra : 0)
        }
        .frame(maxWidth: 460)
        .disabled(model.busy)
    }

    private func locationRow(_ location: VaultLocation) -> some View {
        let label = MobileVaultLabel(location)
        let stacked = typeSize.isAccessibilitySize
        let layout = stacked ? AnyLayout(VStackLayout(alignment: .leading, spacing: 6)) : AnyLayout(HStackLayout(spacing: 10))
        return HStack(spacing: 4) {
            Button { begin(open) } label: {
                layout {
                    if !stacked {
                        Image(systemName: location.remote ? "cloud.fill" : "folder.fill")
                            .font(.body).foregroundStyle(accent).frame(width: 24)
                            .accessibilityHidden(true)
                    }
                    VStack(alignment: .leading, spacing: 3) {
                        Text(verbatim: label.name).font(.subheadline.weight(.semibold)).foregroundStyle(.primary)
                        Text(verbatim: label.source).font(.footnote).foregroundStyle(.secondary)
                    }
                    .lineLimit(stacked ? 2 : 1).truncationMode(.middle).frame(maxWidth: .infinity, alignment: .leading)
                    HStack(spacing: 4) {
                        Text("切换")
                        Image(systemName: "chevron.down").font(.caption).accessibilityHidden(true)
                    }.font(.footnote).fixedSize()
                }
                .frame(maxWidth: .infinity, minHeight: 52, alignment: .leading)
                .contentShape(Rectangle())
            }
            .accessibilityHint("选择其他保险库")
            if !location.remote && location.child == nil {
                // 单文件授权不一定能创建 SQLite 事务日志，保留用户主动补授父目录权限的入口。
                Menu {
                    Button("授权保险库所在目录") { begin { authorize(location) } }
                } label: {
                    Image(systemName: "ellipsis.circle").frame(width: 44, height: 44)
                }.accessibilityLabel("位置选项")
            }
        }
        .padding(.horizontal, 14).padding(.vertical, 6)
    }

    private func credentialField(_ location: VaultLocation) -> some View {
        HStack(spacing: 10) {
            Image(systemName: "lock.fill").foregroundStyle(.secondary).frame(width: 24).accessibilityHidden(true)
            Group {
                if revealed { TextField("主密码或恢复密钥", text: $credential) }
                else { SecureField("主密码或恢复密钥", text: $credential) }
            }
            .textFieldStyle(.plain).privacySensitive().textContentType(.password)
            .autocorrectionDisabled().textInputAutocapitalization(.never)
            .focused($focus, equals: revealed ? .visible : .masked)
            .submitLabel(.go).onSubmit { unlock(location) }
            Button {
                revealed.toggle()
                focus = revealed ? .visible : .masked
            } label: {
                Image(systemName: revealed ? "eye.slash" : "eye").frame(width: 44, height: 44)
            }.accessibilityLabel(revealed ? "隐藏解锁凭据" : "显示解锁凭据")
        }
        .padding(.leading, 14).padding(.trailing, 4).frame(minHeight: 56)
    }

    @ViewBuilder private var feedback: some View {
        if !model.message.isEmpty {
            Text(verbatim: model.message).font(.footnote).foregroundStyle(.red).fixedSize(horizontal: false, vertical: true)
        }
    }

    private func showGenerator() {
        revealed = false
        focus = nil
        generator = true
    }

    private var generatorButton: some View {
        Button(action: showGenerator) {
            Label("密码生成器", systemImage: "die.face.5").font(.subheadline.weight(.medium)).frame(minHeight: 48)
        }
    }
}
#endif
