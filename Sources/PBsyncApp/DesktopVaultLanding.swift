// macOS 未解锁窗口。页面持有本次连接，只有成功打开的保险库才由模型记为最近位置。
#if os(macOS)
import SwiftUI
import PBsyncCore

/// 新输入的服务器凭据与检查过的地址一起流转，不能用于改选后的文件或其他服务器。
enum DesktopVaultTarget {
    case selected(VaultLocation)
    case connected(DesktopVaultServer)

    var location: VaultLocation {
        switch self {
        case .selected(let location): return location
        case .connected(let server): return server.location
        }
    }
}

enum DesktopVaultPage {
    case checking, welcome
    case unlock(DesktopVaultTarget)
    case create(DesktopVaultServer?)
    case connect(String)

    /// 远端缺少凭据时，启动进入连接页；用户主动返回主页时必须能退出连接页。
    static func home(_ location: VaultLocation?, hasLogin: Bool, reconnect: Bool) -> Self {
        guard let location else { return .welcome }
        if location.remote && !hasLogin { return reconnect ? .connect(location.display) : .welcome }
        return .unlock(.selected(location))
    }

    var heading: (image: String, title: String) {
        switch self {
        case .checking, .welcome: return ("gsync", "Gsync")
        case .unlock: return ("VaultLock", "解锁保险库")
        case .create: return ("VaultCreate", "新建保险库")
        case .connect: return ("VaultCloud", "连接服务器")
        }
    }
}

@MainActor struct DesktopVaultLanding: View {
    @ObservedObject var model: UnifiedVaultModel
    @Binding var chosen: VaultLocation?
    @Binding var recovery: String?
    let open: () -> Void
    let authorize: (VaultLocation) -> Void

    @State private var page = DesktopVaultPage.checking
    @State private var generator = false
    @Environment(\.colorScheme) private var scheme

    private var starting: Bool {
        switch page {
        case .welcome, .checking: return true
        default: return false
        }
    }

    var body: some View {
        GeometryReader { area in
            let width = max(0, area.size.width - (area.size.width < 600 ? 32 : 64))
            ScrollView {
                VStack(spacing: starting ? 28 : 16) {
                    header
                    content(width: width)
                    if case .checking = page {
                        ProgressView().controlSize(.small).accessibilityLabel("检查保险库位置")
                    } else {
                        Button { generator = true } label: {
                            Label("密码生成器", systemImage: "die.face.5")
                                .font(.system(size: 14, weight: .medium)).frame(height: 38)
                                .padding(.horizontal, 14).contentShape(Rectangle())
                        }.buttonStyle(.plain).foregroundStyle(pbsyncAccent)
                    }
                }
                .frame(width: min(starting ? 764 : 616, width))
                .padding(.top, 24).padding(.bottom, starting ? 68 : 48)
                .frame(maxWidth: .infinity, minHeight: area.size.height)
            }
        }
        .frame(minWidth: 460, minHeight: 360)
        .navigationTitle("Gsync")
        .background((scheme == .dark ? Color(white: 0.09) : Color(red: 0.957, green: 0.969, blue: 0.965)).ignoresSafeArea())
        .sheet(isPresented: $generator) { VaultPasswordGeneratorView(copyToClipboard: model.bridge.copy) }
        .task(id: chosen) {
            if let chosen { await resolve(chosen, reconnect: true) }
            else if case .checking = page { await resolve(model.recent, reconnect: true) }
        }
    }

    private var header: some View {
        let size: CGFloat = starting ? 84 : 60
        return VStack(spacing: starting ? 4 : 8) {
            Image(page.heading.image).resizable().scaledToFit().frame(width: size, height: size).accessibilityHidden(true)
            Text(page.heading.title).font(.system(size: starting ? 32 : 26, weight: .semibold))
                .accessibilityAddTraits(.isHeader)
        }
    }

    @ViewBuilder private func content(width: CGFloat) -> some View {
        switch page {
        case .checking:
            EmptyView()
        case .welcome:
            DesktopVaultActions(width: width, open: open, create: create, connect: { connect(nil) })
            if !model.message.isEmpty { Text(verbatim: model.message).foregroundStyle(.red) }
        case .unlock(let target):
            DesktopUnlockForm(model: model, location: target.location, open: open, authorize: authorize,
                              submit: { password, biometric in submit(target, password: password, biometric: biometric) })
                .id(target.location.display)
            DesktopVaultActions(width: width, open: nil, create: create, connect: { connect(target.location) })
        case .create(let server):
            DesktopCreateForm(model: model, server: server, home: home,
                              submit: { target, password in submit(target, password: password, creating: true) })
        case .connect(let address):
            DesktopConnectForm(model: model, address: address, home: home, submit: inspect)
        }
    }

    private func create() {
        model.message = ""
        page = .create(nil)
        chosen = nil
    }

    private func connect(_ location: VaultLocation?) {
        model.message = ""
        page = .connect(location.flatMap { $0.remote ? $0.display : nil } ?? "")
        chosen = nil
    }

    private func home() {
        model.message = ""
        page = .checking
        model.run { await resolve(model.recent, reconnect: false) }
    }

    /// 文件提供方和钥匙串可能较晚返回。已改选、锁定或离开首页时忽略结果，避免清理新记录。
    private func resolve(_ location: VaultLocation?, reconnect: Bool) async {
        let epoch = model.epoch
        let selection = chosen
        page = .checking
        let missing = await location?.isMissingLocalFile() == true
        let hasLogin = await location?.hasSavedServerLogin() == true
        guard !Task.isCancelled, epoch == model.epoch, model.session == nil, chosen == selection else { return }
        if let location, missing { forgetMissing(location); return }
        page = .home(location, hasLogin: hasLogin, reconnect: reconnect)
    }

    /// 改选文件失效后由 task(id:) 重新检查上次成功打开的位置。没有可用记录时直接展示欢迎页。
    private func forgetMissing(_ location: VaultLocation) {
        model.forgetMissingLocation(location)
        if chosen != nil {
            page = .checking
            chosen = nil
        } else {
            page = .welcome
        }
    }

    private func inspect(_ server: DesktopVaultServer) {
        let epoch = model.epoch
        model.message = ""
        model.run(landingActivity: "正在连接 WebDAV") {
            let directory = try await server.inspect()
            guard model.epoch == epoch else { return }
            page = directory == .existing ? .unlock(.connected(server)) : .create(server)
        }
    }

    /// 连接与建库之间目录可能变化。提交前再检查一次，最终仍由原生条件写入防止覆盖。
    private func submit(_ target: DesktopVaultTarget, password: String, creating: Bool = false, biometric: Bool = false) {
        let epoch = model.epoch
        let location = target.location
        model.message = ""
        model.run(landingActivity: creating ? "正在创建保险库" : "正在解锁保险库") {
            do {
                switch target {
                case .connected(let server):
                    if creating {
                        let directory = try await server.inspect()
                        guard model.epoch == epoch else { return }
                        if directory == .existing { throw PBError.invalid("此目录已有保险库，请解锁。") }
                    }
                    recovery = try await model.open(location, password: password, create: creating,
                                                    user: server.user, access: server.access, remember: server.remember)
                case .selected:
                    if biometric { try await model.useBiometrics(location, enabling: false) }
                    else { recovery = try await model.open(location, password: password, create: creating) }
                }
            } catch {
                guard model.epoch == epoch else { return }
                if creating && location.remote && (error as? PBError) == .invalid("此目录已有保险库，请解锁。") {
                    page = .unlock(target)
                }
                if !creating, await location.isMissingLocalFile() {
                    guard model.epoch == epoch, model.session == nil else { return }
                    forgetMissing(location)
                    return
                }
                throw error
            }
        }
    }
}
#endif
