// iOS 同步页只管理页面展示。传输和授权由解锁会话持有，切换底栏不会重复启动同步。
#if os(iOS)
import SwiftUI
import PBsyncCore

/// 表单的主次操作共用足够大的触控区，大字号与窄屏自动纵排。
struct MobileActions: View {
    let title: String
    var cancelTitle = "取消"
    var disabled = false
    var progress: String?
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
                        Image(systemName: location.remote ? "cloud.fill" : "folder.fill")
                            .font(.title3).foregroundStyle(.tint).frame(width: 32)
                        VStack(alignment: .leading, spacing: 5) {
                            Text(verbatim: label.name).font(.callout.weight(.semibold)).lineLimit(expanded ? nil : 1).truncationMode(.middle)
                            Text(label.source).font(.footnote).foregroundStyle(.secondary)
                        }
                        Spacer()
                        Image(systemName: expanded ? "chevron.up" : "chevron.down")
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
                row("完整备份", "保存保险库的加密副本", "icloud.and.arrow.up", backup)
                row("恢复到新文件", "恢复并打开新保险库", "clock.arrow.circlepath", restore)
                row("保存恢复密钥", "忘记主密码时用它解锁", "key", recovery)
            }
            if let biometric {
                Section("解锁与安全") { row(biometric, "", "lock", toggleBiometric) }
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
                row("开启同步", "手机和服务器上的改动会自动同步", "cloud") { connecting = true }
            } else {
                VStack(alignment: .leading, spacing: 8) {
                    Text(channel.busy ? "正在同步…" : channel.errorText.isEmpty ? "已开启自动同步" : "同步未完成").font(.subheadline.weight(.semibold))
                    Text(verbatim: channel.address).font(.footnote).foregroundStyle(.secondary)
                        .fixedSize(horizontal: false, vertical: true)
                    if let date = channel.completed {
                        Text("上次同步  " + date.formatted(date: .abbreviated, time: .standard)).font(.footnote)
                    }
                    HStack {
                        Button { channel.now() } label: { Text("立即同步").frame(maxWidth: .infinity, minHeight: 36) }
                            .buttonStyle(.borderedProminent)
                        Button { unlinking = true } label: { Text("断开同步").frame(maxWidth: .infinity, minHeight: 36) }
                            .buttonStyle(.bordered)
                    }.disabled(channel.busy)
                }
            }
            if !channel.errorText.isEmpty { Text(channel.errorText).foregroundStyle(.red) }
        }
    }

    private func row(_ title: String, _ detail: String, _ icon: String, _ action: @escaping () -> Void) -> some View {
        Button(action: action) {
            HStack(spacing: 12) {
                Image(systemName: icon).font(.body).frame(width: 36)
                VStack(alignment: .leading, spacing: 4) {
                    Text(title).font(.subheadline.weight(.medium)).foregroundStyle(.primary)
                    if !detail.isEmpty { Text(detail).font(.footnote).foregroundStyle(.secondary) }
                }
                Spacer()
                Image(systemName: "chevron.right").font(.caption).foregroundStyle(.secondary)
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

    var body: some View {
        NavigationStack {
            Form {
                if let existing {
                    Section("同步文件夹") {
                        Text(target.address)
                        Text(existing ? "请确认这是同一个保险库。解锁后会合并手机和服务器上的改动。" :
                             "服务器上的副本使用相同的主密码。以后解锁本机保险库时会自动同步。").foregroundStyle(.secondary)
                    }
                    Section {
                        SecureField(existing ? "请输入主密码或恢复密钥" : "请输入本地保险库主密码", text: $credential)
                    } header: { Text(existing ? "解锁服务器上的保险库" : "确认当前主密码") } footer: { Text("本机会保存登录信息，用于自动同步。") }
                } else {
                    Section("服务器地址") {
                        TextField("https://example.com/dav/", text: $target.address).keyboardType(.URL)
                    }
                    Section {
                        TextField("用户名", text: $target.user)
                        SecureField("密码", text: $target.access)
                    }
                }
                if !channel.errorText.isEmpty { Text(channel.errorText).foregroundStyle(.red) }
            }
            .font(.subheadline)
            .contentMargins(.top, 8, for: .scrollContent)
            .textInputAutocapitalization(.never).autocorrectionDisabled()
            .scrollDismissesKeyboard(.interactively)
            .navigationTitle(existing == nil ? "开启同步" : existing == true ? "连接已有保险库" : "同步到空文件夹")
            .navigationBarTitleDisplayMode(.inline)
            .safeAreaInset(edge: .bottom) {
                MobileActions(title: channel.busy ? "连接中…" : existing == nil ? "连接" : "确认",
                              cancelTitle: existing == nil ? "取消" : "返回",
                              disabled: existing == nil ? target.address.isEmpty : credential.isEmpty, cancel: {
                    if existing == nil { dismiss() } else { credential = ""; target.access = ""; existing = nil }
                }, submit: {
                    if let existing {
                        channel.connect(target, existing: existing, credential: credential) { dismiss() }
                        credential = ""
                    } else {
                        channel.inspect(target) { checked, found in target = checked; existing = found }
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
