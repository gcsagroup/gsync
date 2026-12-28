// 统一保险库的 macOS 与 iOS 入口。文件选择发生在用户操作中，WebDAV 连接期间没有文档导出或本地缓存。
import SwiftUI
import UniformTypeIdentifiers
import PBsyncCore

/// 子文件名只能是授权目录内的单个普通文件，完整路径仅用于展示，实际打开时仍解析目录书签。
enum VaultSave {
    static func location(folder: VaultLocation?, filename: String) -> VaultLocation? {
        let name = filename.trimmingCharacters(in: .whitespacesAndNewlines)
        guard let folder, let bookmark = folder.permission, folder.child == nil, !name.isEmpty, !name.hasPrefix("."),
              !name.contains("/"), !name.contains(":"), !name.contains("\0") else { return nil }
        let file = name.lowercased().hasSuffix(".gsync") ? name : name + ".gsync"
        guard file.utf8.count <= 255 else { return nil }
        let path = (folder.display as NSString).appendingPathComponent(file)
        return VaultLocation(display: path, permission: bookmark, child: file)
    }
}

private enum FileAction {
    case open, authorizeFolder, create, backup, restore
    #if os(macOS)
    case attach, exportAttachment
    #endif
}

// 手机收藏表单跳转至附件页，账号直接内嵌附件。桌面保留单个文件操作。
private enum EditorAttachmentAction {
    #if os(iOS)
    case manage
    #else
    case add, export(String), replace(String)
    #endif
}
/// 只在当前解锁会话中比较草稿。文件操作通过单独的选择器完成，界面显隐状态不计入修改。
struct VaultEditor: Identifiable {
    var id = UUID()
    var item = "", version = "", parent = "", kind = "login", title = "", url = "", username = "", password = "", notes = ""
    var newFiles: [MobileDraftFile] = []
    #if os(macOS)
    var attachments: [[String:Any]] = []
    #else
    // 只有已保存账号带有附件清单，文件正文仍在预览或下载时单独读取。
    var attachmentSnapshot: MobileAttachmentSnapshot?
    #endif

    /// 回到原值后直接关闭，口令字段按原始 UTF-8 比较，不因 Unicode 等价而遗漏修改。
    func hasChanges(from initial: VaultEditor) -> Bool {
        newFiles != initial.newFiles || title != initial.title || url != initial.url || username != initial.username ||
        !password.utf8.elementsEqual(initial.password.utf8) || notes != initial.notes || parent != initial.parent
    }
}
struct UnifiedVaultView: View {
    @ObservedObject var model: UnifiedVaultModel
    // 恢复密钥只在发起操作的窗口展示，锁定或确认后立即释放。
    @State private var recoveryToSave:String?
    @State private var askRecoveryPassword=false
    @State private var master=""
    @State private var confirm=""
    @State private var filename="我的保险库.gsync"
    @State private var address=""
    @State private var user=""
    @State private var access=""
    @State private var remember=false
    @State private var restoringRemote=false
    @State private var createRemote=false
    @State private var showRemote=false
    @State private var loginError = ""
    @State private var showOutput=false
    @State private var creationFolder: VaultLocation?
    @State private var picking=false
    @State private var action=FileAction.open
    @State private var editor: VaultEditor?
    #if os(iOS)
    @State private var account: VaultEditor?
    @State private var attachmentTarget: MobileAttachmentTarget?
    @State private var pendingAttachments: MobileAttachmentTarget?
    #else
    @State private var attachmentID=""
    @State private var fileDraft: VaultEditor?
    @State private var pendingPicker=false
    #endif
    @State private var showPairing=false
    private enum Page { case library, sync, assistant }
    @State private var page = Page.library
    @State private var composing = false
    @State private var chosen: VaultLocation?
    var body: some View {
        Group {
            if model.session == nil {
                landing.disabled(model.busy)
            } else {
                #if os(macOS)
                if let key = recoveryToSave { recoveryPanel(key) } else { unlocked }
                #else
                unlocked
                    .sheet(isPresented: Binding(get: { recoveryToSave != nil }, set: { if !$0 { recoveryToSave = nil } })) {
                        if let key = recoveryToSave {
                            recoveryPanel(key).presentationDetents([.height(430), .large])
                                .presentationCornerRadius(18)
                                .interactiveDismissDisabled()
                        }
                    }
                #endif
            }
        }
        .simultaneousGesture(TapGesture().onEnded { model.touch() })
        .task { while !Task.isCancelled { try? await Task.sleep(nanoseconds:30_000_000_000); model.checkIdle() } }
        #if os(macOS)
        .sheet(isPresented:$showPairing) { UnifiedPairing(bridge:model.bridge) }
        .background(UnifiedApproval(bridge:model.bridge))
        #endif
        .sheet(isPresented:$askRecoveryPassword) {
            VaultForm(title: "保存恢复密钥", primary: "查看恢复密钥", compact: true, disabled: master.isEmpty,
                      cancel: { master=""; askRecoveryPassword=false }, submit: {
                let key=master; master=""; askRecoveryPassword=false
                model.run { recoveryToSave=try await model.requestRecoveryKey(password:key) }
            }) {
                SecureField("保险库主密码", text:$master)
            }.onDisappear { master="" }
        }
        .sheet(isPresented:$showRemote) { connection }
        .sheet(isPresented: $showOutput, onDismiss: dismissOutput) { output }
        .sheet(item:$editor,onDismiss:finishEditing) { draft in editorForm(draft) }
        .fileImporter(isPresented:$picking,allowedContentTypes: pickerTypes) { result in
            do { try selected(result.get()) }
            catch {
                master=""; confirm=""
                #if os(macOS)
                fileDraft=nil
                #endif
                if (error as NSError).code != NSUserCancelledError { model.report(error) }
            }
        }
        .confirmationDialog("替换现有备份？",isPresented:$confirmReplace) {
            Button("替换",role:.destructive) { if let (url,name,key)=pendingBackup { exportBackup(url,name,key,true) }; pendingBackup=nil }
            Button("取消",role:.cancel) { pendingBackup=nil }
        }
        // 手机正文与列表、表单共用系统次标题字级，仍跟随动态字体缩放。
        #if os(iOS)
        .font(.subheadline)
        #else
        .font(.callout)
        #endif
        .onChange(of:model.epoch) { _,_ in
            #if os(iOS)
            account = nil
            attachmentTarget = nil
            pendingAttachments = nil
            #else
            pendingPicker=false; fileDraft=nil
            #endif
            page = .library; composing = false; recoveryToSave=nil; askRecoveryPassword=false; showPairing=false; pendingBackup=nil; confirmReplace=false; editor=nil; master=""; confirm=""; access=""; showRemote=false; showOutput=false; creationFolder=nil; picking=false; chosen=nil
        }
    }
    private func recoveryPanel(_ key: String) -> some View {
        RecoveryKeyCard(vaultName: model.recent.map { MobileVaultLabel($0).name } ?? "", key:key, copy:{
            #if os(macOS)
            return model.bridge.copy(key)
            #else
            AppModel.copyLocal(key)
            return true
            #endif
        }, finish:{ recoveryToSave=nil })
    }

    private var unlocked: some View {
        NavigationStack {
            VStack {
                #if os(iOS)
                if page == .assistant {
                    MobileAssistantView(assistant: model.assistant, composing: $composing)
                } else if page == .sync, let location = model.recent {
                    syncPage(location)
                } else {
                    MobileLibraryPage(model: model, composing: $composing, create: { kind in
                        model.message = ""
                        showEditor(VaultEditor(parent: model.trail.last?.id ?? "", kind: kind))
                    }, edit: { row in model.run { try await edit(row) } },
                       attachments: { row in
                           attachmentTarget = MobileAttachmentTarget(item: row.id, books: model.books, epoch: model.epoch)
                       },
                       recover: { row in model.run { try await recover(row) } })
                }
                #else
                library
                #endif
                if !model.message.isEmpty { Text(model.message).padding(8) }
            }
            .disabled(model.busy)
            #if os(iOS)
            .safeAreaInset(edge: .bottom, spacing: 0) { if !composing { navigation } }
            .toolbar(page == .library ? .hidden : .visible, for: .navigationBar)
            .navigationBarTitleDisplayMode(.inline)
            // 导航仅绑定页面是否打开，账号和口令不进入可恢复的导航路径。
            .navigationDestination(isPresented: Binding(get: { account != nil }, set: { if !$0 { account = nil } })) {
                if let account { editorForm(account).id(account.id) }
            }
            .navigationDestination(item: $attachmentTarget) { target in
                MobileAttachmentPage(model: model, target: target)
            }
            #endif
            .navigationTitle(page == .assistant ? "AI 助手" : page == .sync ? "同步" : model.trash ? "回收站":(model.books ? "收藏夹":"密码库"))
            .toolbar {
                if model.busy { ProgressView() }
                #if os(iOS)
                if page == .assistant {
                    AssistantSettingsButton(assistant: model.assistant)
                }
                Button { model.lock() } label: { MobileActionIcon.lock.label("锁定") }
                #else
                Button("锁定") { model.lock() }
                #endif
            }
        }
    }

    /// 等编辑表单释放口令后再导航。关闭动画期间若已锁定，不能把旧条目带到新会话。
    private func finishEditing() {
        #if os(iOS)
        if let target = pendingAttachments, target.epoch == model.epoch { attachmentTarget = target }
        pendingAttachments = nil
        #else
        if pendingPicker { pendingPicker=false; picking=true }
        #endif
    }
    private var pickerTypes: [UTType] {
        switch action {
        case .open: return [UTType(filenameExtension:"gsync", conformingTo:.data) ?? .data]
        #if os(macOS)
        case .attach: return [.data]
        #endif
        default: return [.folder]
        }
    }
    #if os(iOS)
    /// 按当前可用宽度切换底栏，横竖屏和分屏共用相同规则。纯图标仍保留读屏标签和整格热区。
    private var navigation: some View {
        ViewThatFits(in: .horizontal) {
            navigationBar(iconsOnly: false).frame(minWidth: 360)
            navigationBar(iconsOnly: true)
        }
        .disabled(model.busy)
        .background(Color(uiColor: .systemBackground))
        .overlay(alignment: .top) { Divider() }
    }

    private func navigationBar(iconsOnly: Bool) -> some View {
        HStack(spacing: 0) {
            tab("收藏夹", (.starTab, .starSelected), page == .library && model.books, iconsOnly) { browse(true) }
            tab("密码库", (.keyTab, .keySelected), page == .library && !model.books, iconsOnly) { browse(false) }
            tab("同步", (.syncTab, .syncSelected), page == .sync, iconsOnly) { page = .sync; model.message = "" }
            tab("AI 助手", (.chatTab, .chatSelected), page == .assistant, iconsOnly) { page = .assistant; model.message = "" }
        }
    }

    private func tab(_ title: String, _ icons: (normal: MobileActionIcon, active: MobileActionIcon),
                     _ selected: Bool, _ iconsOnly: Bool, action: @escaping () -> Void) -> some View {
        Button(action: action) {
            VStack(spacing: 5) {
                (selected ? icons.active : icons.normal).image
                if !iconsOnly { Text(title).font(.caption) }
            }
            .foregroundStyle(selected ? pbsyncAccent : Color.secondary)
            .frame(maxWidth: .infinity, minHeight: iconsOnly ? 52 : 62).contentShape(Rectangle())
        }
        .buttonStyle(.plain)
        .accessibilityLabel(title)
        .accessibilityAddTraits(selected ? .isSelected : [])
    }

    private func browse(_ books: Bool) {
        page = .library
        model.browseSpace(books)
    }

    private func syncPage(_ location: VaultLocation) -> some View {
        let file = try? model.deviceBinding(location)
        let enabled = file.map { BiometricUnlock.configured($0) } ?? false
        let biometric = file == nil ? nil : BiometricUnlock.name.map { (enabled ? "关闭 " : "启用 ") + $0 + " 解锁" }
        return MobileSyncPage(channel: model.sync, location: location,
            backup: { prepare(.backup) }, restore: { prepare(.restore) },
            recovery: { master=""; askRecoveryPassword=true }, biometric: biometric,
            toggleBiometric: {
                guard let file else { return }
                model.run {
                    if enabled { try BiometricUnlock.remove(file) }
                    else { try await model.useBiometrics(location, enabling: true) }
                }
            })
    }

    // iPhone 和 iPad 共享入口，文件选择和登录信息仍由原窗口持有。锁定时销毁密码框与独立生成器。
    @MainActor private var landing: some View {
        MobileVaultLanding(model: model, chosen: $chosen, open: chooseExisting, authorize: authorizeFolder, create: {
            action = .create
            creationFolder = nil
            picking = true
        }, connect: {
            address = model.recent?.remote == true ? model.recent?.display ?? "" : ""
            createRemote = false
            restoringRemote = false
            remember = false
            loginError = ""
            master = ""
            confirm = ""
            access = ""
            showRemote = true
        })
        .id(model.epoch)
    }
    #else
    // 桌面入口在窗口内切换页面，复用系统选择器和恢复密钥交付流程。
    @MainActor private var landing: some View {
        DesktopVaultLanding(model: model, chosen: $chosen, recovery: $recoveryToSave,
                            open: chooseExisting, authorize: authorizeFolder)
            .id(model.epoch)
    }
    #endif

    private func chooseExisting() {
        action = .open
        picking = true
    }

    private func authorizeFolder(_ location: VaultLocation) {
        chosen = location
        action = .authorizeFolder
        picking = true
    }

    private var connection: some View {
        let creating = createRemote || restoringRemote
        let connecting = !restoringRemote && model.busy
        return VaultForm(title: "登录服务器", primary: restoringRemote ? "恢复到空文件夹" : "连接",
                         progress: connecting ? (creating ? "正在创建保险库" : "正在连接服务器") : nil,
                         disabled: address.isEmpty || master.isEmpty || (creating && master != confirm),
                         cancel: { showRemote=false }, submit: connectServer) {
            // 记住登录信息仅针对服务器账号，保险库主密码单独输入。
            Section {
                #if os(iOS)
                MobileServerAddressField(address: $address)
                #else
                TextField("服务器地址", text: $address)
                #endif
                TextField("用户名", text: $user)
                    #if os(iOS)
                    .autocorrectionDisabled().textInputAutocapitalization(.never)
                    #endif
                #if os(iOS)
                MobileSecretField("密码", text: $access, subject: "服务器密码")
                #else
                SecureField("密码", text: $access)
                #endif
                if !restoringRemote { Toggle("记住用户名和密码", isOn: $remember) }
            }
            Section(creating ? "设置保险库主密码" : "解锁保险库") {
                if !restoringRemote {
                    Toggle("在空文件夹中新建保险库", isOn: $createRemote)
                        .onChange(of: createRemote) { _, _ in master = ""; confirm = "" }
                }
                #if os(iOS)
                MobileSecretField(creating ? "主密码" : "主密码或恢复密钥", text: $master).id(creating)
                if creating {
                    MobileSecretField("确认主密码", text: $confirm)
                    if !confirm.isEmpty && master != confirm {
                        Text("两次输入的主密码不一致").font(.footnote).foregroundStyle(.red)
                    }
                }
                #else
                SecureField(creating ? "主密码" : "主密码或恢复密钥", text: $master)
                if creating { SecureField("确认主密码", text: $confirm) }
                #endif
            }
            if !loginError.isEmpty {
                Text(verbatim: loginError).font(.footnote).foregroundStyle(.red).fixedSize(horizontal: false, vertical: true)
            }
        }
        .interactiveDismissDisabled(connecting)
        .disabled(connecting)
        .onDisappear { master=""; access=""; confirm=""; loginError="" }
    }

    private func connectServer() {
        let location = VaultLocation(display: address.trimmingCharacters(in: .whitespacesAndNewlines), permission: nil)
        let key = master, login = access
        if restoringRemote {
            showRemote=false
            model.run {
                _=try await model.call("restoreRemote",["address":location.display,"user":user,"access":login,"password":key])
                model.message="已恢复到服务器"
            }
            return
        }
        // 登录进度和失败都留在当前表单，后台锁定后旧请求不能再发布错误或关闭新表单。
        let epoch = model.epoch
        loginError = ""
        model.run {
            do {
                let recovery = try await model.open(location, password: key, create: createRemote,
                                                    user: user, access: login, remember: remember)
                guard epoch == model.epoch else { return }
                showRemote = false
                recoveryToSave = recovery
            } catch {
                guard epoch == model.epoch else { return }
                loginError = VaultLandingFeedback.message(for: error, fallback: "无法连接服务器，请检查地址和网络。")
            }
        }
    }

    /// 目录选择器关闭后再展示文件名和密码。取消表单时不保留授权或口令。
    private func dismissOutput() {
        creationFolder=nil; master=""; confirm=""
        if pendingBackup != nil { confirmReplace=true }
    }

    private var output: some View {
        let target = VaultSave.location(folder: creationFolder, filename: filename)
        let title = action == .create ? "新建保险库" : action == .backup ? "完整备份" : "恢复到新文件"
        return VaultForm(title: title, primary: action == .create ? "创建" : "保存", compact: true,
                         disabled: target == nil || master.isEmpty || master != confirm || model.busy,
                         cancel: { showOutput=false }, submit: {
            guard let target, !model.busy else { return }
            let key = master
            showOutput=false
            if action == .create {
                model.run(landingActivity: "正在创建保险库") {
                    recoveryToSave = try await model.open(target, password: key, create: true)
                }
            } else {
                guard let folder = creationFolder, let name = target.child else { return }
                do { try saveCopy(folder, name, key) } catch { model.report(error) }
            }
        }) {
            TextField("文件名",text:$filename)
            #if os(iOS)
            MobileSecretField(action == .backup ? "备份文件的主密码" : "新保险库的主密码", text: $master)
            MobileSecretField("确认主密码", text: $confirm)
            if !confirm.isEmpty && master != confirm {
                Text("两次输入的主密码不一致").font(.footnote).foregroundStyle(.red)
            }
            #else
            SecureField(action == .backup ? "备份文件的主密码" : "新保险库的主密码", text: $master)
            SecureField("确认主密码",text:$confirm)
            #endif
        }
    }

    #if os(macOS)
    private var library: some View {
        VStack {
            Picker("内容",selection:Binding(get:{model.books},set:{ books in
                model.run { model.books=books; model.trail=[]; try await model.load() }
            })) { Text("收藏夹").tag(true); Text("密码库").tag(false) }.pickerStyle(.segmented)
            HStack {
                if let folder=model.trail.last {
                    Button("返回 · "+folder.title) { model.run { model.trail.removeLast(); try await model.load() } }
                }
                Spacer()
                Menu("更多操作") {
                    Button(model.books ? "新增收藏":"新增账号") { editor=VaultEditor(parent:model.trail.last?.id ?? "",kind:model.books ? "bookmark":"login") }
                    if model.books { Button("新建文件夹") { editor=VaultEditor(parent:model.trail.last?.id ?? "",kind:"folder") } }
                    Button("浏览器配对") { showPairing=true }
                    Button(model.trash ? "返回列表":"回收站") {
                        model.run { model.trash.toggle(); model.trail=[]; try await model.load() }
                    }
                    if let location=model.recent, let name=BiometricUnlock.name, let file=try? model.deviceBinding(location) {
                        if BiometricUnlock.configured(file) {
                            Button("关闭 "+name+" 解锁") { model.run { try BiometricUnlock.remove(file) } }
                        } else {
                            Button("启用 "+name+" 解锁") { model.run { try await model.useBiometrics(location,enabling:true) } }
                        }
                    }
                    Button("保存恢复密钥") { master=""; askRecoveryPassword=true }
                    Button("导出完整备份") { prepare(.backup) }
                    Button("恢复到新保险库") { prepare(.restore) }
                    if model.recent?.remote==false {
                        Button("恢复到服务器空目录") {
                            address=""; user=""; access=""; master=""; confirm=""; restoringRemote=true; showRemote=true
                        }
                    }
                }
            }
            List {
                ForEach(model.rows) { row in
                    Button {
                        model.run {
                            if model.trash { try await recover(row) }
                            else if row.kind=="folder" { model.trail.append(row); try await model.load() }
                            else { try await edit(row) }
                        }
                    } label: { Label(row.title,systemImage:row.kind=="folder" ? "folder":(model.books ? "bookmark":"key")) }
                    .contextMenu {
                        if model.trash { Button("恢复") { model.run { try await recover(row) } } }
                        else { Button("查看与编辑") { model.run { try await edit(row) } } }
                    }
                }
                if model.more { Button("显示更多收藏") { model.run { try await model.load(append:true) } } }
            }
        }.padding()
    }
    #endif
    private func recover(_ row:UnifiedRow) async throws {
        let record=try await model.call("detail",["books":model.books,"id":row.id])
        guard let value=try JSONSerialization.jsonObject(with:record) as? [String:Any], value["deleted"] as? Bool==true,
              let version=value["id"] as? String else { throw PBError.conflict }
        _=try await model.call("recover",["books":model.books,"id":row.id,"expected":version])
        try await model.load()
    }
    private func prepare(_ next: FileAction) {
        action=next; filename=next == .backup ? "保险库备份.gsync":"恢复的保险库.gsync"
        master=""; confirm=""; creationFolder=nil; picking=true
    }
    /// 账号页与附件预览共用导航栈，收藏和桌面端沿用原有表单。
    private func showEditor(_ draft: VaultEditor) {
        #if os(iOS)
        if draft.kind == "login" {
            account = draft
            return
        }
        #endif
        editor = draft
    }

    private func finishEntry() {
        #if os(iOS)
        account = nil
        #endif
        editor = nil
    }

    private func edit(_ row:UnifiedRow) async throws {
        let data=try await model.call("detail",["books":model.books,"id":row.id])
        guard let rev=try JSONSerialization.jsonObject(with:data) as? [String:Any], let version=rev["id"] as? String,
              let item=rev["item"] as? [String:Any] else { throw PBError.damaged }
        let fields=item["fields"] as? [String:String] ?? [:]
        // 搜索到打开编辑器之间可能发生同步，字段和版本号必须来自同一修订。
        let urls = item["urls"] as? [String] ?? []
        var draft = VaultEditor(item: row.id, version: version, parent: item["parentID"] as? String ?? row.parent,
                                kind: row.kind, title: item["title"] as? String ?? row.title, url: urls.first ?? "",
                                username: fields["username"] ?? "", password: fields["password"] ?? "",
                                notes: item["notes"] as? String ?? "")
        #if os(macOS)
        draft.attachments = item["attachments"] as? [[String: Any]] ?? []
        #else
        if draft.kind == "login" {
            let target = MobileAttachmentTarget(item: row.id, books: model.books, epoch: model.epoch)
            draft.attachmentSnapshot = try MobileAttachmentSnapshot(response: data, target: target)
        }
        #endif
        showEditor(draft)
    }
    private func editorForm(_ draft:VaultEditor) -> some View {
        VaultEntryForm(model:model,initial:draft,onSave:{ value in
            model.run {
                try await model.saveEntry(value)
                finishEntry()
                try await model.load()
            }
        },onDelete:{ version in
            model.run {
                _=try await model.call("delete",["books":model.books,"id":draft.item,"expected":version])
                finishEntry()
                try await model.load()
            }
        },onFile:{ operation in
            #if os(iOS)
            pendingAttachments = MobileAttachmentTarget(item: draft.item, books: model.books, epoch: model.epoch)
            editor = nil
            #else
            // 只跨选择器保留条目标识和修订，立即释放编辑器中的密码及备注。
            fileDraft=VaultEditor(item:draft.item,version:draft.version)
            switch operation {
            case .add: attachmentID=""; action = .attach
            case .export(let id): attachmentID=id; action = .exportAttachment
            case .replace(let id): attachmentID=id; action = .attach
            }
            pendingPicker=true; editor=nil
            #endif
        })
        .disabled(model.busy).safeAreaInset(edge:.bottom, spacing:0) {
            if !model.message.isEmpty { Text(model.message).font(.callout).padding(6) }
        }
    }
    private func selected(_ url:URL) throws {
        if action == .create || action == .backup || action == .restore {
            // 先取得目录书签再显示表单，取消选址或授权失败时不收集口令、不创建文件。
            creationFolder = try VaultLocation.file(url)
            if action == .create { filename = "我的保险库.gsync" }
            master = ""
            confirm = ""
            showOutput = true
            return
        }
        if action == .open {
            chosen = try VaultLocation.file(url)
            master = ""
            return
        }
        if action == .authorizeFolder {
            // 部分文档提供方只授权单文件。选择父目录后，SQLite 才能在同一授权范围创建事务日志。
            guard let previous=chosen else { throw PBError.unauthorized }
            let name=URL(fileURLWithPath:previous.display).lastPathComponent
            let location=try VaultLocation.file(url,child:name)
            guard url.appendingPathComponent(name).standardizedFileURL.path==URL(fileURLWithPath:previous.display).standardizedFileURL.path
            else { throw PBError.invalid("请选择保险库文件所在的文件夹。") }
            chosen = location
            return
        }
        #if os(macOS)
        if action == .attach || action == .exportAttachment {
            guard let ref=fileDraft, model.session != nil else { throw PBError.locked }
            fileDraft=nil
            let export=action == .exportAttachment, id=attachmentID
            model.run {
                let granted=url.startAccessingSecurityScopedResource()
                defer { if granted { url.stopAccessingSecurityScopedResource() } }
                var args:[String:Any]=["id":ref.item,"expected":ref.version,"books":model.books,"attachment":id]
                if export {
                    let bytes=try await model.call("attachment",args)
                    let encoded=try JSONDecoder().decode(String.self,from:bytes)
                    guard let data=Data(base64Encoded:encoded) else { throw PBError.damaged }
                    // 不使用远端附件名构造路径。系统目录选择配合不可覆盖的新文件防止路径穿越。
                    try data.write(to:url.appendingPathComponent("附件-"+id),options:[.withoutOverwriting])
                } else {
                    let handle=try FileHandle(forReadingFrom:url); defer { try? handle.close() }
                    let limit=10*1024*1024
                    // 文档提供方可能短读；必须读到 EOF 才能发布整件附件。
                    var bytes=Data()
                    while let chunk=try handle.read(upToCount:min(262144,limit-bytes.count+1)), !chunk.isEmpty {
                        bytes.append(chunk)
                        guard bytes.count<=limit else { throw PBError.invalid("每个附件不能超过 10 MB。") }
                    }
                    args["name"]=url.lastPathComponent; args["data"]=bytes.base64EncodedString()
                    _=try await model.call("attach",args)
                }
                try await model.load()
            }
            return
        }
        #endif
    }

    private func saveCopy(_ folder: VaultLocation, _ name: String, _ key: String) throws {
        let (url, _) = try folder.resolve()
        // 备份替换确认等待原表单关闭，避免两个模态窗口同时争用呈现。
        let file=url.appendingPathComponent(name)
        let granted=url.startAccessingSecurityScopedResource()
        // 导出和恢复默认独占创建；替换旧备份需要系统界面明确确认。
        if action == .backup && FileManager.default.fileExists(atPath:file.path) {
            if granted { url.stopAccessingSecurityScopedResource() }
            pendingBackup=(url,name,key)
        } else {
            if granted { url.stopAccessingSecurityScopedResource() }
            exportBackup(url,name,key,false)
        }
    }
    @State private var pendingBackup:(URL,String,String)?
    @State private var confirmReplace=false
    private func exportBackup(_ url:URL,_ name:String,_ pass:String,_ replace:Bool) {
        model.run {
            let granted=url.startAccessingSecurityScopedResource()
            defer { if granted { url.stopAccessingSecurityScopedResource() } }
            _=try await model.call("backup",["path":url.appendingPathComponent(name).path,"password":pass,"replace":replace])
            #if os(iOS)
            if action == .restore {
                let restored = try VaultLocation.file(url, child: name)
                try await model.open(restored, password: pass, create: false)
                page = .library
            }
            #endif
            model.message="已校验并保存 "+name
        }
    }
}

private struct VaultEntryForm: View {
    @Environment(\.dismiss) var dismiss
    let model: UnifiedVaultModel
    @State var value: VaultEditor
    #if os(iOS)
    private let original: VaultEditor
    @State private var discarding = false
    @State private var needsSave = false
    #endif
    let onSave: (VaultEditor) -> Void, onDelete: (String) -> Void, onFile: (EditorAttachmentAction) -> Void
    init(model: UnifiedVaultModel, initial: VaultEditor, onSave: @escaping (VaultEditor) -> Void,
         onDelete: @escaping (String) -> Void, onFile: @escaping (EditorAttachmentAction) -> Void) {
        self.model = model
        #if os(iOS)
        original = initial
        #endif
        _value=State(initialValue:initial); self.onSave=onSave; self.onDelete=onDelete; self.onFile=onFile
    }
    @State private var deleting=false
    // 显隐属于这次编辑。锁定或切换条目时，父视图销毁表单，新表单默认隐藏。
    @State private var passwordVisible=false
    #if os(iOS)
    @State private var generating=false
    private enum Input { case title, url, username, password, notes }
    @FocusState private var input: Input?

    /// 保留字段名称，避免填完后难以区分标题、网址和账号。键盘“下一项”沿实际可见字段前进。
    private func entryField(_ label: String, text: Binding<String>, field: Input, next: Input) -> some View {
        VStack(alignment: .leading, spacing: 4) {
            Text(label).font(.caption).foregroundStyle(.secondary).accessibilityHidden(true)
            TextField(label, text: text).focused($input, equals: field)
                .keyboardType(field == .url ? .URL : .default)
                .autocorrectionDisabled(field != .title)
                .textInputAutocapitalization(field == .title ? .sentences : .never)
                .submitLabel(.next).onSubmit { input = next }
                .frame(minHeight: 36)
        }
    }
    #endif
    private func closeEditor() {
        #if os(iOS)
        if value.hasChanges(from: original) {
            input = nil
            passwordVisible = false
            discarding = true
            return
        }
        #endif
        dismiss()
    }

    private var missingTitle: Bool {
        value.title.trimmingCharacters(in: .whitespacesAndNewlines).isEmpty
    }

    var body: some View {
        Group {
            #if os(iOS)
            if value.kind == "login" {
                accountPage
            } else {
                form.interactiveDismissDisabled(value.hasChanges(from: original))
            }
            #else
            form
            #endif
        }
        #if os(iOS)
        .confirmationDialog("放弃未保存的更改？", isPresented: $discarding, titleVisibility: .visible) {
            Button("放弃更改", role: .destructive) { dismiss() }
            Button("继续编辑", role: .cancel) {}
        }
        .alert("请先保存更改，再操作附件", isPresented: $needsSave) {
            Button("继续编辑", role: .cancel) {}
        }
        #endif
        .confirmationDialog("移到回收站？", isPresented: $deleting) {
            Button("移到回收站", role: .destructive) { onDelete(value.version) }
        }
    }

    private var form: some View {
        let name = value.kind == "folder" ? "文件夹" : value.kind == "login" ? "账号" : "收藏"
        return VaultForm(title: (value.item.isEmpty ? "新增" : "编辑") + name, primary: "保存",
                         disabled: missingTitle, cancel: closeEditor, submit: { onSave(value) }) {
            fields
        }
    }

    @ViewBuilder private var fields: some View {
        #if os(iOS)
        entryField("标题", text: $value.title, field: .title, next: value.kind == "folder" ? .notes : .url)
        if value.kind != "folder" {
            entryField("网址", text: $value.url, field: .url, next: value.kind == "login" ? .username : .notes)
        }
        #else
        TextField("标题",text:$value.title)
        if value.kind != "folder" { TextField("网址",text:$value.url) }
        #endif
        if value.kind=="login" {
            #if os(iOS)
            entryField("用户名", text: $value.username, field: .username, next: .password)
            #else
            TextField("用户名",text:$value.username)
            #endif
            LabeledContent("密码") {
                HStack(spacing:8) {
                    Group {
                        if passwordVisible { TextField("密码",text:$value.password) }
                        else { SecureField("密码",text:$value.password) }
                    }
                    .labelsHidden().privacySensitive().textContentType(.password)
                    .autocorrectionDisabled()
                    #if os(iOS)
                    .textInputAutocapitalization(.never)
                    .focused($input, equals: .password).submitLabel(.next).onSubmit { input = .notes }
                    #endif
                    Button { passwordVisible.toggle() } label: {
                        #if os(iOS)
                        (passwordVisible ? MobileActionIcon.eyeOff : .eye).label(passwordVisible ? "隐藏密码" : "显示密码")
                            .labelStyle(.iconOnly).frame(minWidth: 44, minHeight: 44)
                        #else
                        Label(passwordVisible ? "隐藏密码":"显示密码",systemImage:passwordVisible ? "eye.slash":"eye")
                            .labelStyle(.iconOnly).frame(minWidth:44,minHeight:44)
                        #endif
                    }
                    .buttonStyle(.borderless).help(passwordVisible ? "隐藏密码":"显示密码")
                }
            }
            #if os(iOS)
            Button { input = nil; passwordVisible = false; generating = true } label: {
                MobileActionIcon.dice.label("密码生成器").frame(minHeight: 44)
            }
            .frame(maxWidth: .infinity, alignment: .trailing)
            .sheet(isPresented: $generating) {
                VaultPasswordGeneratorView(fill: { value.password = $0; passwordVisible = false })
            }
            #endif
        }
        #if os(iOS)
        if value.kind == "login" {
            VStack(alignment: .leading, spacing: 4) {
                Text("备注").font(.caption).foregroundStyle(.secondary).accessibilityHidden(true)
                TextField("添加备注", text: $value.notes, axis: .vertical)
                    .focused($input, equals: .notes).lineLimit(2...6)
            }
        } else {
            TextField("备注", text: $value.notes, axis: .vertical)
                .focused($input, equals: .notes).lineLimit(2...6)
        }
        #else
        TextField("备注", text: $value.notes, axis: .vertical)
        #endif
        if !value.item.isEmpty {
            #if os(iOS)
            if value.kind != "login" {
                Button { manageAttachments() } label: { MobileActionIcon.attach.label("附件") }
                Button("移到回收站", role: .destructive) { deleting = true }
            }
            #else
            if value.kind == "login" {
                Menu {
                    attachmentActions
                    Divider()
                    Button("移到回收站",role:.destructive) { deleting=true }
                } label: { Label("更多操作",systemImage:"ellipsis.circle") }
            } else {
                attachmentActions
                Button("移到回收站",role:.destructive) { deleting=true }
            }
            #endif
        }
    }

    #if os(iOS)
    /// 独立账号页使用单个滚动容器。预览返回继续使用同一草稿，离开页面时收起明文密码。
    private var accountPage: some View {
        ScrollView {
            VStack(alignment: .leading, spacing: 0) {
                VStack(alignment: .leading, spacing: 12) { fields }
                    .textFieldStyle(.roundedBorder)
                    .padding(16)
                    .background(Color(uiColor: .systemBackground))
                let count = value.attachmentSnapshot?.files.count ?? value.newFiles.count
                Text(count == 0 ? "附件" : "附件  ·  \(count)")
                    .font(.subheadline.weight(.semibold))
                    .accessibilityAddTraits(.isHeader)
                    .padding(.horizontal, 18).padding(.top, 16)
                if value.item.isEmpty {
                    MobileDraftAttachments(model: model, epoch: model.epoch, files: $value.newFiles)
                } else if let snapshot = value.attachmentSnapshot, snapshot.target.epoch == model.epoch {
                    MobileAttachmentSection(model: model, snapshot: snapshot) { updated in
                        // 只采纳本次操作的回执，保留输入内容和原始比较基准，后续保存仍检查同步冲突。
                        value.attachmentSnapshot = updated
                        value.version = updated.version
                    }
                }
            }
        }
        .background(Color(uiColor: .systemBackground).overlay(pbsyncAccent.opacity(0.04)))
        .scrollDismissesKeyboard(.interactively)
        .privacySensitive()
        .navigationTitle(value.item.isEmpty ? "新增账号" : "编辑账号")
        .navigationBarTitleDisplayMode(.inline)
        .toolbar(.visible, for: .navigationBar)
        .navigationBarBackButtonHidden(true)
        .toolbar {
            ToolbarItem(placement: .topBarLeading) {
                Button(action: closeEditor) { MobileActionIcon.back.image.frame(width: 44, height: 44) }
                    .accessibilityLabel("返回列表")
                    .disabled(model.busy)
            }
            ToolbarItemGroup(placement: .topBarTrailing) {
                if !value.item.isEmpty {
                    Menu {
                        Button(role: .destructive) { deleting = true } label: {
                            MobileActionIcon.trash.label("移到回收站")
                        }
                    } label: { MobileActionIcon.more.image }
                    .accessibilityLabel("更多操作")
                    .disabled(model.busy)
                }
                Button("保存") { input = nil; passwordVisible = false; onSave(value) }
                    .fontWeight(.semibold)
                    .disabled(missingTitle || model.busy)
            }
        }
        // 文件面板在 iPad 上可能只覆盖局部区域，开始选择就收起键盘并遮住口令。
        .onReceive(model.$attachmentPicker) { picker in
            if picker.id != nil { input = nil; passwordVisible = false }
        }
        .onDisappear { input = nil; passwordVisible = false }
    }

    // 收藏表单需要先关闭才能导航，不能在跳转时丢失尚未保存的字段。
    private func manageAttachments() {
        input = nil
        passwordVisible = false
        if value.hasChanges(from: original) { needsSave = true; return }
        onFile(.manage)
    }
    #else
    @ViewBuilder private var attachmentActions: some View {
        ForEach(value.attachments.indices, id: \.self) { index in
            if let name = value.attachments[index]["name"] as? String, let id = value.attachments[index]["id"] as? String {
                Menu(name) {
                    Button("导出附件") { onFile(.export(id)) }
                    Button("替换附件") { onFile(.replace(id)) }
                }
            }
        }
        Button("添加附件") { onFile(.add) }
    }
    #endif
}

/// 表单内容共享，iOS 将操作固定在键盘上方，桌面沿用普通表单按钮。
private struct VaultForm<Content: View>: View {
    let title, primary: String
    var compact = false
    var progress: String?
    let disabled: Bool
    let cancel, submit: () -> Void
    @ViewBuilder let content: () -> Content

    var body: some View {
        #if os(iOS)
        NavigationStack {
            Form { content() }
                .font(.subheadline)
                .contentMargins(.top, 8, for: .scrollContent)
                .scrollDismissesKeyboard(.interactively)
                .navigationTitle(title).navigationBarTitleDisplayMode(.inline)
                .safeAreaInset(edge: .bottom) {
                    MobileActions(title: primary, disabled: disabled, progress: progress,
                                  cancel: cancel, submit: submit)
                }
        }
        .presentationDetents(compact ? [.medium, .large] : [.large])
        .presentationCornerRadius(18)
        .presentationDragIndicator(.visible)
        #else
        Form {
            content()
            HStack { Button("取消", action: cancel); Button(primary, action: submit).disabled(disabled) }
        }.formStyle(.grouped).padding()
        #endif
    }
}
