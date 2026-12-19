// macOS 解锁、新建与连接表单各自持有输入草稿。主密码只在提交时交给窗口，不保存在最近位置。
#if os(macOS)
import SwiftUI
import UniformTypeIdentifiers
import PBsyncCore

@MainActor struct DesktopUnlockForm: View {
    @ObservedObject var model: UnifiedVaultModel
    let location: VaultLocation
    let open: () -> Void
    let authorize: (VaultLocation) -> Void
    let submit: (String, Bool) -> Void
    @State private var password = ""
    @State private var biometric: String?

    var body: some View {
        VStack(alignment: .leading, spacing: 18) {
            DesktopVaultLocationRow(location: location, creating: false, choose: {
                password = ""
                model.message = ""
                open()
            }, authorize: {
                password = ""
                model.message = ""
                authorize(location)
            })
            VStack(spacing: 7) {
                HStack {
                    Text("解锁凭据").font(.system(size: 14, weight: .semibold))
                    Spacer()
                    DesktopVaultFeedback(message: model.message)
                }
                VaultUnlockRow(minimumField: 210) {
                    DesktopVaultSecret(placeholder: "请输入主密码或恢复密钥", value: $password, autofocus: true, submit: unlock)
                    HStack(spacing: 10) {
                        DesktopVaultSubmit(title: "解锁", busy: model.busy, action: unlock)
                        if let biometric {
                            Button(biometric) { password = ""; submit("", true) }.controlSize(.large)
                        }
                    }
                }
            }
        }
        .padding(.horizontal, 26).padding(.vertical, 24)
        .modifier(DesktopVaultCard())
        .onChange(of: password) { _, _ in if !model.busy { model.message = "" } }
        .task(id: location) {
            // 钥匙串查询只随本地位置变化，仍由系统在实际解锁时做用户验证。
            biometric = nil
            if !location.remote, let name = BiometricUnlock.name, let file = try? model.deviceBinding(location),
               BiometricUnlock.configured(file) { biometric = name }
        }
    }

    private func unlock() {
        guard !model.busy else { return }
        guard !password.isEmpty else { model.message = "请输入主密码或恢复密钥"; return }
        let key = password
        password = ""
        submit(key, false)
    }
}

@MainActor struct DesktopCreateForm: View {
    @ObservedObject var model: UnifiedVaultModel
    let server: DesktopVaultServer?
    let home: () -> Void
    let submit: (DesktopVaultTarget, String) -> Void
    @State private var folder: VaultLocation?
    @State private var picking = false
    @State private var filename = "我的保险库.gsync"
    @State private var master = ""
    @State private var confirm = ""
    @State private var confirmFocus: UUID?
    @FocusState private var filenameFocused: Bool

    var body: some View {
        VStack(alignment: .leading, spacing: 18) {
            DesktopVaultLocationRow(location: server?.location ?? localFile ?? folder, creating: true, choose: { picking = true })
            if server == nil {
                DesktopVaultField(title: "文件名") {
                    TextField("请设置文件名", text: $filename).focused($filenameFocused)
                        .onSubmit { if folder == nil { picking = true } }
                }
            }
            HStack(alignment: .top, spacing: 14) {
                DesktopVaultField(title: "主密码") {
                    DesktopVaultSecret(placeholder: "请设置主密码", value: $master, autofocus: true,
                                       submit: { confirmFocus = UUID() })
                }
                DesktopVaultField(title: "确认主密码") {
                    DesktopVaultSecret(placeholder: "请再次输入主密码", value: $confirm,
                                       focusRequest: confirmFocus, submit: create)
                }
            }
            DesktopFormActions(title: "创建保险库", model: model, home: home, submit: create)
        }
        .padding(.horizontal, 26).padding(.vertical, 24)
        .modifier(DesktopVaultCard())
        .onChange(of: filename) { _, _ in model.message = "" }
        .onChange(of: master) { _, _ in if !model.busy { model.message = "" } }
        .onChange(of: confirm) { _, _ in if !model.busy { model.message = "" } }
        .fileImporter(isPresented: $picking, allowedContentTypes: [.folder]) { result in
            // 授权目录让 SQLite 可以在相同作用域内创建事务日志。这里只保存书签，不预创建文件。
            do {
                folder = try VaultLocation.file(result.get())
                model.message = ""
                filenameFocused = true
            } catch {
                if (error as NSError).code != NSUserCancelledError { model.report(error) }
            }
        }
    }

    private var localFile: VaultLocation? {
        VaultSave.location(folder: folder, filename: filename)
    }

    private func create() {
        guard !model.busy else { return }
        let target: DesktopVaultTarget
        if let server { target = .connected(server) }
        else {
            guard folder != nil else { model.message = "请选择保存位置"; return }
            guard let localFile else { model.message = "请输入有效的文件名"; return }
            target = .selected(localFile)
        }
        guard !master.isEmpty else { model.message = "请设置主密码"; return }
        guard master == confirm else { model.message = "两次输入的主密码不一致"; return }
        let key = master
        master = ""
        confirm = ""
        submit(target, key)
    }
}

@MainActor struct DesktopConnectForm: View {
    @ObservedObject var model: UnifiedVaultModel
    @State var address: String
    let home: () -> Void
    let submit: (DesktopVaultServer) -> Void
    @State private var user = ""
    @State private var access = ""
    @State private var remember = false
    @State private var accessFocus: UUID?
    private enum Field { case address, user }
    @FocusState private var focus: Field?

    var body: some View {
        VStack(alignment: .leading, spacing: 18) {
            DesktopVaultField(title: "服务器地址") {
                TextField("https://example.com/dav/", text: $address)
                    .focused($focus, equals: .address).onSubmit { focus = .user }
            }
            HStack(alignment: .top, spacing: 14) {
                DesktopVaultField(title: "用户名") {
                    TextField("请输入用户名", text: $user).focused($focus, equals: .user)
                        .onSubmit { accessFocus = UUID() }
                }
                DesktopVaultField(title: "密码") {
                    DesktopVaultSecret(placeholder: "请输入服务器密码", value: $access,
                                       focusRequest: accessFocus, submit: connect)
                }
            }
            Toggle("记住访问凭据", isOn: $remember)
            DesktopFormActions(title: "连接", model: model, home: home, submit: connect)
        }
        .padding(.horizontal, 26).padding(.vertical, 24)
        .modifier(DesktopVaultCard())
        .onAppear { focus = address.isEmpty ? .address : .user }
        .onChange(of: address) { _, _ in model.message = "" }
        .onChange(of: user) { _, _ in model.message = "" }
        .onChange(of: access) { _, _ in if !model.busy { model.message = "" } }
    }

    private func connect() {
        guard !model.busy else { return }
        do {
            let server = try DesktopVaultServer(address: address, user: user, access: access, remember: remember)
            access = ""
            submit(server)
        } catch { model.report(error) }
    }
}

private struct DesktopVaultField<Content: View>: View {
    let title: String
    @ViewBuilder let content: () -> Content
    var body: some View {
        VStack(alignment: .leading, spacing: 7) {
            Text(title).font(.system(size: 14, weight: .semibold))
            content().controlSize(.large).autocorrectionDisabled().frame(maxWidth: .infinity, minHeight: 40)
        }
    }
}

private struct DesktopVaultFeedback: View {
    let message: String
    var body: some View {
        if !message.isEmpty {
            Text(verbatim: message).font(.system(size: 13)).foregroundStyle(.red)
                .fixedSize(horizontal: false, vertical: true)
        }
    }
}

@MainActor private struct DesktopFormActions: View {
    let title: String
    @ObservedObject var model: UnifiedVaultModel
    let home: () -> Void
    let submit: () -> Void

    var body: some View {
        HStack(spacing: 10) {
            DesktopVaultFeedback(message: model.message)
            Spacer(minLength: 0)
            Button(action: home) { Label("返回主页", systemImage: "house") }
                .controlSize(.large).keyboardShortcut(.cancelAction).fixedSize()
            DesktopVaultSubmit(title: title, busy: model.busy, action: submit)
        }
    }
}
#endif
