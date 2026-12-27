// iOS 同步页只管理页面展示。传输和授权由解锁会话持有，切换底栏不会重复启动同步。
#if os(iOS)
import SwiftUI
import PBsyncCore

/// 服务器凭据和主密码单独管理显隐。提交、退到后台或离开表单时一律重新遮盖。
struct MobileSecretField: View {
    private let hint: String
    private let subject: String
    @Binding private var text: String
    @Environment(\.isEnabled) private var enabled
    @Environment(\.scenePhase) private var phase
    @State private var revealed = false
    private enum Field { case visible, masked }
    @FocusState private var focus: Field?

    init(_ hint: String, text: Binding<String>, subject: String? = nil) {
        self.hint = hint
        self.subject = subject ?? hint
        _text = text
    }

    var body: some View {
        HStack(spacing: 8) {
            Group {
                if revealed { TextField(hint, text: $text).focused($focus, equals: .visible) }
                else { SecureField(hint, text: $text).focused($focus, equals: .masked) }
            }
            .autocorrectionDisabled().textInputAutocapitalization(.never)
            .privacySensitive()
            Button {
                let resume = focus != nil
                revealed.toggle()
                if resume { focus = revealed ? .visible : .masked }
            } label: {
                (revealed ? MobileActionIcon.eyeOff : .eye).image
                    .frame(width: 44, height: 44).contentShape(Rectangle())
            }
            .buttonStyle(.borderless)
            .accessibilityLabel((revealed ? "隐藏" : "显示") + subject)
        }
        .onChange(of: enabled) { _, active in if !active { revealed = false } }
        .onChange(of: phase) { _, state in if state != .active { revealed = false } }
        .onDisappear { revealed = false }
    }
}

/// 直连与同步共用空白提示。只有用户明确填写 HTTP 地址时才展示账号明文传输提醒。
struct MobileServerAddressField: View {
    @Binding var address: String

    var body: some View {
        TextField("服务器地址", text: $address, prompt: Text("请输入服务器地址"))
            .keyboardType(.URL).autocorrectionDisabled().textInputAutocapitalization(.never)
        if address.trimmingCharacters(in: .whitespacesAndNewlines).lowercased().hasPrefix("http://") {
            Text("HTTP 会明文传输用户名和密码，请仅在可信局域网使用。")
                .font(.footnote).foregroundStyle(.orange)
        }
    }
}

/// 表单的主次操作共用足够大的触控区，大字号与窄屏自动纵排。
struct MobileActions: View {
    let title: String
    var cancelTitle = "取消"
    var disabled = false
    var progress: String?
    var shortcut: (icon: MobileActionIcon, title: String, count: Int, action: () -> Void)?
    let cancel: () -> Void
    let submit: () -> Void

    var body: some View {
        ViewThatFits(in: .horizontal) {
            HStack(spacing: 12) { buttons }
            VStack(spacing: 10) { buttons }
        }
        .font(.subheadline)
        .padding(.horizontal, 20).padding(.vertical, 12)
        .background(.bar)
    }

    @ViewBuilder private var buttons: some View {
        // 快捷入口不参与主次按钮的等宽分配。大字号下与它们一起切换到纵向布局。
        if let shortcut {
            Button(action: shortcut.action) {
                HStack(spacing: 6) {
                    shortcut.icon.image
                    Text(shortcut.title)
                    if shortcut.count > 0 {
                        Text(String(shortcut.count)).font(.footnote.weight(.medium))
                            .padding(.horizontal, 5).frame(minWidth: 22, minHeight: 22)
                            .background(pbsyncAccent.opacity(0.12), in: Capsule())
                    }
                }
                .fixedSize(horizontal: true, vertical: false)
                .frame(minHeight: 48).contentShape(Rectangle())
            }
            .disabled(progress != nil)
        }
        Button(action: cancel) {
            Text(cancelTitle).fixedSize(horizontal: true, vertical: false)
                .frame(maxWidth: .infinity, minHeight: 38)
        }.buttonStyle(.bordered)
        Button(action: submit) {
            // 保留原标题的尺寸，避免进度出现后改变等宽布局或触发横纵切换。
            Text(title).fixedSize(horizontal: true, vertical: false)
                .opacity(progress == nil ? 1 : 0)
                .frame(maxWidth: .infinity, minHeight: 38)
                .overlay {
                    if progress != nil { ProgressView().tint(.white).accessibilityHidden(true) }
                }
                .accessibilityLabel(Text(progress ?? title))
        }.buttonStyle(.borderedProminent).disabled(disabled)
    }
}

struct MobileSyncPage: View {
    @ObservedObject var channel: MobileVaultSync
    let location: VaultLocation
    let backup, restore, recovery: () -> Void
    let biometric: String?
    let toggleBiometric: () -> Void
    @State private var expanded = false
    @State private var connecting = false
    @State private var unlinking = false

    var body: some View {
        List {
            let label = MobileVaultLabel(location)
            // 当前库是唯一带底色的摘要行，其余操作直接使用原生列表分隔线。
            Button { expanded.toggle() } label: {
                VStack(alignment: .leading, spacing: 6) {
                    HStack(spacing: 8) {
                        (location.remote ? MobileActionIcon.cloud : .folder).image
                            .foregroundStyle(.tint).frame(width: 32)
                        VStack(alignment: .leading, spacing: 5) {
                            Text(verbatim: label.name).font(.callout.weight(.semibold)).lineLimit(expanded ? nil : 1).truncationMode(.middle)
                            Text(label.source).font(.footnote).foregroundStyle(.secondary)
                        }
                        Spacer()
                        MobileActionIcon.down.image.rotationEffect(.degrees(expanded ? 180 : 0))
                            .foregroundStyle(.tint).frame(width: 28)
                    }
                    if expanded {
                        Text(verbatim: location.display).font(.footnote).foregroundStyle(.secondary)
                            .fixedSize(horizontal: false, vertical: true).privacySensitive()
                    }
                }
                .padding(8).frame(maxWidth: .infinity, minHeight: 68)
                .background(pbsyncAccent.opacity(0.10), in: RoundedRectangle(cornerRadius: 12))
                .contentShape(Rectangle())
            }
            .buttonStyle(.plain)
            .listRowInsets(EdgeInsets(top: 4, leading: 16, bottom: 4, trailing: 16))
            .listRowSeparator(.hidden)
            if !location.remote { connection }
            Section("备份与恢复") {
                row("完整备份", "保存保险库的加密副本", .backup, backup)
                row("恢复到新文件", "恢复并打开新保险库", .restore, restore)
                row("保存恢复密钥", "忘记主密码时用它解锁", .key, recovery)
            }
            if let biometric {
                Section("解锁与安全") { row(biometric, "", .biometric, toggleBiometric) }
            }
        }
        .listStyle(.plain)
        .textCase(nil)
        .sheet(isPresented: $connecting) { MobileSyncSetup(channel: channel) }
        .confirmationDialog("断开同步？", isPresented: $unlinking, titleVisibility: .visible) {
            Button("断开同步", role: .destructive) { channel.unlink() }
        } message: { Text("此设备将停止同步并删除保存的登录信息。手机和服务器上的文件都会保留。") }
    }

    private var connection: some View {
        Section("服务器同步") {
            if channel.address.isEmpty {
                row("开启同步", "手机和服务器上的改动会自动同步", .cloud) { connecting = true }
            } else {
                syncCard
            }
            if !channel.errorText.isEmpty { Text(channel.errorText).foregroundStyle(.red) }
        }
    }

    /// 前台状态只反映会话进度，刷新按钮可提前触发一次检查，不影响自动调度。
    private var syncCard: some View {
        VStack(spacing: 0) {
            HStack(spacing: 12) {
                Group {
                    if channel.busy { ProgressView().tint(pbsyncAccent) }
                    else { MobileActionIcon.cloud.image.foregroundStyle(.tint) }
                }
                .frame(width: 40, height: 40)
                .background(pbsyncAccent.opacity(0.10), in: Circle())
                .accessibilityHidden(true)
                VStack(alignment: .leading, spacing: 3) {
                    Text(channel.busy ? "正在同步…" : channel.errorText.isEmpty ? "已开启自动同步" : "同步未完成")
                        .font(.subheadline.weight(.semibold))
                    if let date = channel.completed {
                        let style: Date.FormatStyle.DateStyle = Calendar.current.isDateInToday(date) ? .omitted : .abbreviated
                        Text("上次同步  " + date.formatted(date: style, time: .standard))
                            .font(.footnote).foregroundStyle(.secondary)
                    }
                }
                Spacer(minLength: 0)
                Button { channel.now() } label: {
                    MobileActionIcon.reload.image.frame(width: 44, height: 44).contentShape(Rectangle())
                }.accessibilityLabel("立即同步")
            }.frame(minHeight: 64)
            Divider().padding(.trailing, 8)
            // 目录尾部用于区分同一服务器上的库。长地址和大字号改为分行，不截断路径。
            ViewThatFits(in: .horizontal) {
                HStack(spacing: 8) {
                    addressLabel.fixedSize()
                    Spacer(minLength: 0)
                    unlinkButton.fixedSize()
                }
                VStack(alignment: .trailing, spacing: 0) {
                    addressLabel.frame(maxWidth: .infinity, alignment: .leading).padding(.top, 8)
                    unlinkButton
                }
            }
        }
        .padding(.leading, 14).padding(.trailing, 6).padding(.vertical, 3)
        .overlay(RoundedRectangle(cornerRadius: 14).stroke(pbsyncAccent.opacity(0.18), lineWidth: 1))
        .buttonStyle(.borderless)
        .disabled(channel.busy)
        .listRowSeparator(.hidden)
    }

    private var addressLabel: some View {
        Text(verbatim: channel.address).font(.footnote).foregroundStyle(.secondary)
            .fixedSize(horizontal: false, vertical: true).privacySensitive()
    }

    private var unlinkButton: some View {
        Button { unlinking = true } label: {
            Text("断开同步").font(.footnote.weight(.medium))
                .frame(minHeight: 44).padding(.horizontal, 8).contentShape(Rectangle())
        }
    }

    private func row(_ title: String, _ detail: String, _ icon: MobileActionIcon, _ action: @escaping () -> Void) -> some View {
        Button(action: action) {
            HStack(spacing: 12) {
                icon.image.frame(width: 36)
                VStack(alignment: .leading, spacing: 4) {
                    Text(title).font(.subheadline.weight(.medium)).foregroundStyle(.primary)
                    if !detail.isEmpty { Text(detail).font(.footnote).foregroundStyle(.secondary) }
                }
                Spacer()
                MobileActionIcon.forward.image.foregroundStyle(.secondary)
            }.frame(minHeight: 48).contentShape(Rectangle())
        }
        .listRowInsets(EdgeInsets(top: 8, leading: 16, bottom: 8, trailing: 16))
    }
}

/// 和桌面保持两步连接，只有服务器返回后才展示对应的确认信息。
private struct MobileSyncSetup: View {
    @ObservedObject var channel: MobileVaultSync
    @Environment(\.dismiss) private var dismiss
    @State private var target = MobileSyncTarget()
    @State private var existing: Bool?
    @State private var credential = ""
    @State private var feedback = ""

    var body: some View {
        NavigationStack {
            Form {
                if let existing {
                    Section("同步文件夹") {
                        Text(target.address)
                        Text(existing ? "请确认是同一保险库，解锁后将合并改动。" :
                             "使用同一主密码，解锁后自动同步。").foregroundStyle(.secondary)
                    }
                    Section {
                        MobileSecretField(existing ? "主密码或恢复密钥" : "当前主密码", text: $credential)
                    } header: { Text(existing ? "解锁服务器上的保险库" : "确认当前主密码") }
                } else {
                    Section("服务器地址") {
                        MobileServerAddressField(address: $target.address)
                    }
                    Section {
                        TextField("用户名", text: $target.user)
                        MobileSecretField("密码", text: $target.access, subject: "服务器密码")
                    }
                }
                if !feedback.isEmpty { Text(feedback).foregroundStyle(.red) }
            }
            .font(.subheadline)
            .contentMargins(.top, 8, for: .scrollContent)
            .textInputAutocapitalization(.never).autocorrectionDisabled()
            .scrollDismissesKeyboard(.interactively)
            .navigationTitle(existing == nil ? "开启同步" : existing == true ? "连接已有保险库" : "同步到空文件夹")
            .navigationBarTitleDisplayMode(.inline)
            .safeAreaInset(edge: .bottom) {
                MobileActions(title: existing == nil ? "连接" : "确认",
                              cancelTitle: existing == nil ? "取消" : "返回",
                              disabled: existing == nil ? target.address.trimmingCharacters(in: .whitespacesAndNewlines).isEmpty : credential.isEmpty,
                              progress: channel.busy ? "正在连接…" : nil, cancel: {
                    feedback = ""
                    if existing == nil { dismiss() } else { credential = ""; target.access = ""; existing = nil }
                }, submit: {
                    feedback = ""
                    if let existing {
                        channel.connect(target, existing: existing, credential: credential, failed: { feedback = $0 }) { dismiss() }
                        credential = ""
                    } else {
                        channel.inspect(target, failed: { feedback = $0 }) { checked, found in target = checked; existing = found }
                    }
                })
            }
            .disabled(channel.busy)
        }
        .interactiveDismissDisabled(channel.busy)
        .presentationDetents([.medium, .large])
        .presentationCornerRadius(18)
        .presentationContentInteraction(.scrolls)
        .presentationDragIndicator(.visible)
        .onDisappear { credential = ""; target = MobileSyncTarget() }
    }
}
#endif
