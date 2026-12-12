// 统一保险库的 macOS 与 iOS 入口。文件选择发生在用户操作中，WebDAV 连接期间没有文档导出或本地缓存。
import SwiftUI
import UniformTypeIdentifiers
import PBsyncCore

private enum FileAction { case open, authorizeFolder, create, backup, restore, attach, exportAttachment }
struct VaultEditor: Identifiable {
    var id = UUID()
    var item = "", version = "", kind = "login", title = "", url = "", username = "", password = "", notes = ""
    var attachments: [[String:Any]] = []
}
extension VaultEditor {
    /// 展示值和保存时的修订条件均来自同一次详情读取。
    init(revision data: Data) throws {
        guard let revision = try JSONSerialization.jsonObject(with: data) as? [String: Any],
              let version = revision["id"] as? String, let item = revision["item"] as? [String: Any],
              let itemID = item["id"] as? String, let kind = item["kind"] as? String,
              let title = item["title"] as? String, let urls = item["urls"] as? [String],
              let fields = item["fields"] as? [String: String] else { throw PBError.damaged }
        self.init(item: itemID, version: version, kind: kind, title: title, url: urls.first ?? "",
                  username: fields["username"] ?? "", password: fields["password"] ?? "",
                  notes: item["notes"] as? String ?? "", attachments: item["attachments"] as? [[String: Any]] ?? [])
    }
}
struct UnifiedVaultView: View {
    @ObservedObject var model: UnifiedVaultModel
    let openLegacy: () -> Void
    // 恢复密钥只在发起操作的窗口展示，锁定或确认后立即释放。
    @State private var recoveryToSave:String?
    @State private var askRecoveryPassword=false
    @State private var master=""
    @State private var confirm=""
    @State private var filename="我的保险库.pbsync"
    @State private var address=""
    @State private var user=""
    @State private var access=""
    @State private var remember=false
    @State private var restoringRemote=false
    @State private var createRemote=false
    @State private var showRemote=false
    @State private var showOutput=false
    @State private var picking=false
    @State private var action=FileAction.open
    @State private var editor: VaultEditor?
    @State private var attachmentID=""
    @State private var pendingPicker=false
    @State private var showPairing=false
    @State private var chosen: VaultLocation?
    private enum UnlockFocus:Hashable { case masked, visible }
    @FocusState private var passwordFocus: UnlockFocus?
    @State private var showUnlockCredential=false
    @ScaledMetric(relativeTo:.body) private var minimumField:CGFloat=190
    @Environment(\.scenePhase) private var phase
    var body: some View {
        Group {
            if model.session != nil, let key=recoveryToSave {
                RecoveryKeyCard(key:key, copy:{
                    #if os(macOS)
                    return model.bridge.copy(key)
                    #else
                    AppModel.copyLocal(key)
                    return true
                    #endif
                }, finish:{ recoveryToSave=nil })
            } else if model.session == nil {
                landing.disabled(model.busy)
            } else {
                NavigationStack {
                    VStack {
                        library
                        if !model.message.isEmpty { Text(model.message).font(.callout).padding(8) }
                    }
                    .disabled(model.busy)
                    #if os(iOS)
                    .navigationBarTitleDisplayMode(.inline)
                    #endif
                    .navigationTitle(model.trash ? "回收站":(model.books ? "收藏夹":"密码库"))
                    .toolbar {
                        if model.busy { ProgressView() }
                        Button("锁定") { model.lock() }
                    }
                }
            }
        }
        .simultaneousGesture(TapGesture().onEnded { model.touch() })
        .task { while !Task.isCancelled { try? await Task.sleep(nanoseconds:30_000_000_000); model.checkIdle() } }
        #if os(macOS)
        .sheet(isPresented:$showPairing) { UnifiedPairing(bridge:model.bridge) }
        .background(UnifiedApproval(bridge:model.bridge))
        #endif
        .sheet(isPresented:$askRecoveryPassword) {
            Form {
                SecureField("保险库主密码",text:$master)
                Button("查看恢复密钥") {
                    let key=master; master=""; askRecoveryPassword=false
                    model.run { recoveryToSave=try await model.requestRecoveryKey(password:key) }
                }.disabled(master.isEmpty)
                Button("取消") { master=""; askRecoveryPassword=false }
            }.formStyle(.grouped).padding().onDisappear { master="" }
        }
        .sheet(isPresented:$showRemote) { connection }
        .sheet(isPresented:$showOutput,onDismiss:presentPendingPicker) { output }
        .sheet(item:$editor,onDismiss:presentPendingPicker) { draft in editorForm(draft) }
        .fileImporter(isPresented:$picking,allowedContentTypes: action == .open || action == .attach ? [.data]:[.folder]) { result in
            do { try selected(result.get()) }
            catch { master=""; confirm=""; fileDraft=nil; if (error as NSError).code != NSUserCancelledError { model.message=error.localizedDescription } }
        }
        .confirmationDialog("替换现有备份？",isPresented:$confirmReplace) {
            Button("替换",role:.destructive) { if let (url,name,key)=pendingBackup { exportBackup(url,name,key,true) }; pendingBackup=nil }
            Button("取消",role:.cancel) { pendingBackup=nil }
        }
        // 使用系统语义字号，表单和列表随用户的动态字体设置缩放。
        .font(.callout)
        .onChange(of:model.epoch) { _,_ in
            recoveryToSave=nil; askRecoveryPassword=false; showPairing=false; pendingPicker=false; fileDraft=nil; pendingBackup=nil; confirmReplace=false; editor=nil; master=""; confirm=""; access=""; showRemote=false; showOutput=false; picking=false; chosen=nil
        }
    }
    /// 等系统完成前一张表单的关闭动画再展示文件选择器，避免 iOS 丢弃第二次呈现。
    private func presentPendingPicker() {
        if pendingPicker { pendingPicker=false; picking=true }
    }
    private var landing: some View {
        let location=chosen ?? model.recent
        return VaultLandingCard(title:"Gsync",activity:model.landingActivity,centeredBrand:true) {
            if let location {
                VStack(alignment:.leading,spacing:0) {
                    Text("数据库路径").font(.caption).foregroundStyle(.secondary)
                    // 路径、文件选择和目录授权共用一行，图标随路径文字居中。
                    HStack(alignment:.center,spacing:4) {
                        Text(location.display).font(.callout).lineLimit(1).truncationMode(.middle).textSelection(.enabled)
                        Spacer(minLength:0)
                        if !location.remote && location.child == nil {
                            Menu {
                                Button("授权保险库所在目录") { hideCredential(); chosen=location; action = .authorizeFolder; picking=true }
                            } label: { Image(systemName:"ellipsis.circle") }
                            .accessibilityLabel("位置选项").fixedSize()
                        }
                        Button(action:chooseExisting) {
                            Image(systemName:"folder").frame(width:44,height:44)
                        }.buttonStyle(.plain).foregroundStyle(pbsyncAccent).accessibilityLabel("打开保险库").help("打开保险库")
                    }
                    Divider()
                }
                VaultUnlockRow(minimumField:minimumField) {
                    HStack(spacing:6) {
                        Image(systemName:"lock").foregroundStyle(pbsyncAccent).accessibilityHidden(true)
                        Group {
                            if showUnlockCredential { TextField("主密码或恢复密钥",text:$master) }
                            else { SecureField("主密码或恢复密钥",text:$master) }
                        }.textFieldStyle(.plain).privacySensitive().textContentType(.password).autocorrectionDisabled()
                        #if os(iOS)
                        .textInputAutocapitalization(.never)
                        #endif
                        .focused($passwordFocus,equals:showUnlockCredential ? .visible:.masked).onSubmit { unlock(location) }
                        Button {
                            showUnlockCredential.toggle()
                            passwordFocus=showUnlockCredential ? .visible:.masked
                        } label: {
                            Image(systemName:showUnlockCredential ? "eye.slash":"eye").frame(width:40,height:44)
                        }.buttonStyle(.plain).foregroundStyle(pbsyncAccent)
                        .accessibilityLabel(showUnlockCredential ? "隐藏解锁凭据":"显示解锁凭据")
                    }.padding(.leading,10).frame(minHeight:46)
                    .overlay(RoundedRectangle(cornerRadius:10).strokeBorder(passwordFocus != nil ? pbsyncAccent:Color.secondary.opacity(0.55)).allowsHitTesting(false))
                    Button { unlock(location) } label: { Text("解锁").frame(minWidth:58) }
                        .buttonStyle(VaultLandingButton(primary:true)).disabled(master.isEmpty)
                }
                if let name=BiometricUnlock.name, let binding=try? model.deviceBinding(location), BiometricUnlock.configured(binding) {
                    Button("使用 "+name+" 解锁") { master=""; model.run(landingActivity:"正在解锁保险库") { try await model.useBiometrics(location,enabling:false) } }
                        .buttonStyle(VaultLandingButton())
                }
            } else {
                openButton.buttonStyle(VaultLandingButton(primary:true))
            }
            if !model.message.isEmpty { Text(model.message).font(.callout).foregroundStyle(.red) }
        } footer: {
            HStack(spacing:20) {
                Button("旧版数据空间", action: openLegacy)
                Button("新建保险库") { hideCredential(); action = .create; confirm=""; showOutput=true }
                Button("连接 WebDAV") {
                    hideCredential()
                    address=model.recent?.remote==true ? model.recent?.display ?? "":""
                    createRemote=false; access=""; restoringRemote=false; showRemote=true
                }
            }.buttonStyle(VaultLandingLink())
        }
        .onChange(of:phase) { _,state in if state != .active { showUnlockCredential=false } }
        .onDisappear { showUnlockCredential=false }
        #if os(macOS)
        .onAppear { passwordFocus = location != nil ? .masked:nil }
        .onChange(of:model.busy) { _,busy in
            if !busy && location != nil { passwordFocus = .masked }
        }
        #endif
    }
    private var openButton:some View {
        Button("打开保险库",action:chooseExisting)
    }
    private func chooseExisting() {
        hideCredential(); action = .open; picking=true
    }
    private func hideCredential() {
        master=""; showUnlockCredential=false
    }
    private func unlock(_ location: VaultLocation) {
        let key=master; hideCredential()
        model.run(landingActivity:location.remote ? "正在连接 WebDAV":"正在解锁保险库") { _ = try await model.open(location,password:key,create:false) }
    }
    private var connection: some View {
        Form {
            TextField("WebDAV 地址",text:$address)
            TextField("WebDAV 用户名",text:$user)
            SecureField("WebDAV 访问密码",text:$access)
            if !restoringRemote { Toggle("记住访问凭据",isOn:$remember) }
            SecureField(createRemote || restoringRemote ? "保险库主密码":"主密码或恢复密钥",text:$master)
            if !restoringRemote { Toggle("在空目录中新建保险库",isOn:$createRemote).onChange(of:createRemote) { _,_ in master=""; confirm="" } }
            if createRemote || restoringRemote { SecureField("确认主密码",text:$confirm) }
            Button(restoringRemote ? "恢复到空 WebDAV 目录":"连接") {
                guard !master.isEmpty, !(createRemote || restoringRemote) || master==confirm else { return }
                let location=VaultLocation(display:address,permission:nil), key=master, login=access
                master=""; access=""; confirm=""; showRemote=false
                model.run(landingActivity:createRemote ? "正在创建保险库":"正在连接 WebDAV") {
                    if restoringRemote {
                        _=try await model.call("restoreRemote",["address":location.display,"user":user,"access":login,"password":key])
                        model.message="已恢复到 WebDAV"
                    } else { recoveryToSave=try await model.open(location,password:key,create:createRemote,user:user,access:login,remember:remember) }
                }
            }.disabled(address.isEmpty || master.isEmpty || ((createRemote || restoringRemote) && master != confirm))
            Button("取消") { master=""; access=""; confirm=""; showRemote=false }
        }.formStyle(.grouped).padding()
    }
    private var output: some View {
        Form {
            TextField("文件名",text:$filename)
            SecureField("目标保险库主密码",text:$master)
            SecureField("确认主密码",text:$confirm)
            Button("选择保存目录") { pendingPicker=true; showOutput=false }
                .disabled(master.isEmpty || master != confirm || filename.isEmpty || filename.hasPrefix(".") || filename.contains("/"))
            Button("取消") { master=""; confirm=""; showOutput=false }
        }.formStyle(.grouped).padding()
    }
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
                Menu("保险库操作") {
                    Button(model.books ? "新增收藏":"新增账号") { editor=VaultEditor(kind:model.books ? "bookmark":"login") }
                    if model.books { Button("新建文件夹") { editor=VaultEditor(kind:"folder") } }
                    #if os(macOS)
                    Button("浏览器配对") { showPairing=true }
                    #endif
                    Button(model.trash ? "返回条目":"回收站") {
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
                        Button("恢复到空 WebDAV 目录") {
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
                            else { try await edit(row.id) }
                        }
                    } label: { Label(row.title,systemImage:row.kind=="folder" ? "folder":(model.books ? "bookmark":"key")) }
                    .contextMenu {
                        if model.trash { Button("恢复条目") { model.run { try await recover(row) } } }
                        else { Button("查看与编辑") { model.run { try await edit(row.id) } } }
                    }
                }
                if model.more { Button("显示更多收藏") { model.run { try await model.load(append:true) } } }
            }
        }.padding()
    }
    private func recover(_ row:UnifiedRow) async throws {
        let record=try await model.call("detail",["books":model.books,"id":row.id])
        guard let value=try JSONSerialization.jsonObject(with:record) as? [String:Any], value["deleted"] as? Bool==true,
              let version=value["id"] as? String else { throw PBError.conflict }
        _=try await model.call("recover",["books":model.books,"id":row.id,"expected":version])
        try await model.load()
    }
    private func prepare(_ next: FileAction) {
        action=next; filename=next == .backup ? "保险库备份.pbsync":"恢复的保险库.pbsync"
        master=""; confirm=""; showOutput=true
    }
    private func edit(_ id: String) async throws {
        let detail = try await model.call("detail", ["books": model.books, "id": id])
        editor = try VaultEditor(revision: detail)
    }
    @State private var fileDraft: VaultEditor?
    private func editorForm(_ draft:VaultEditor) -> some View {
        VaultEntryForm(initial:draft,onSave:{ value in
            model.run {
                _=try await model.call("save",["id":value.item,"expected":value.version,"books":model.books,"kind":value.kind,
                    "parent":model.trail.last?.id ?? "","title":value.title,"url":value.url,"username":value.username,
                    "password":value.password,"notes":value.notes])
                editor=nil
                try await model.load()
            }
        },onDelete:{
            model.run {
                _=try await model.call("delete",["books":model.books,"id":draft.item,"expected":draft.version]); editor=nil; try await model.load()
            }
        },onFile:{ exporting,id in
            // 只跨选择器保留条目标识和修订，立即释放编辑器中的密码及备注。
            fileDraft=VaultEditor(item:draft.item,version:draft.version)
            attachmentID=id; action=exporting ? .exportAttachment:.attach
            pendingPicker=true; editor=nil
        }).disabled(model.busy).overlay(alignment:.bottom) {
            if !model.message.isEmpty { Text(model.message).font(.callout).padding(6) }
        }
    }
    private func selected(_ url:URL) throws {
        if action == .open { chosen=try VaultLocation.file(url); master=""; passwordFocus = .masked; return }
        if action == .authorizeFolder {
            // 部分文档提供方只授权单文件。选择父目录后，SQLite 才能在同一授权范围创建事务日志。
            guard let previous=chosen else { throw PBError.unauthorized }
            let name=URL(fileURLWithPath:previous.display).lastPathComponent
            let location=try VaultLocation.file(url,child:name)
            guard url.appendingPathComponent(name).standardizedFileURL.path==URL(fileURLWithPath:previous.display).standardizedFileURL.path
            else { throw PBError.invalid("请选择所示保险库的父目录。") }
            chosen=location; passwordFocus = .masked; return
        }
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
                        guard bytes.count<=limit else { throw PBError.invalid("单个附件不能超过 10 MiB。") }
                    }
                    args["name"]=url.lastPathComponent; args["data"]=bytes.base64EncodedString()
                    _=try await model.call("attach",args)
                }
                try await model.load()
            }
            return
        }
        let key=master, mode=action
        master=""; confirm=""
        let name=filename.hasSuffix(".pbsync") ? filename:filename+".pbsync"
        if mode == .create {
            let location=try VaultLocation.file(url,child:name)
            model.run(landingActivity:"正在创建保险库") { recoveryToSave=try await model.open(location,password:key,create:true) }
        } else {
            let file=url.appendingPathComponent(name)
            let granted=url.startAccessingSecurityScopedResource()
            // 导出和恢复默认独占创建；替换旧备份需要系统界面明确确认。
            if mode == .backup && FileManager.default.fileExists(atPath:file.path) {
                if granted { url.stopAccessingSecurityScopedResource() }
                pendingBackup=(url,name,key); confirmReplace=true
            } else {
                if granted { url.stopAccessingSecurityScopedResource() }
                exportBackup(url,name,key,false)
            }
        }
    }
    @State private var pendingBackup:(URL,String,String)?
    @State private var confirmReplace=false
    private func exportBackup(_ url:URL,_ name:String,_ pass:String,_ replace:Bool) {
        model.run {
            let granted=url.startAccessingSecurityScopedResource()
            defer { if granted { url.stopAccessingSecurityScopedResource() } }
            _=try await model.call("backup",["path":url.appendingPathComponent(name).path,"password":pass,"replace":replace])
            model.message="已校验并保存 "+name
        }
    }
}

private struct VaultEntryForm: View {
    @Environment(\.dismiss) var dismiss
    @State var value: VaultEditor
    var onSave:(VaultEditor)->Void, onDelete:()->Void, onFile:(Bool,String)->Void
    init(initial:VaultEditor,onSave:@escaping(VaultEditor)->Void,onDelete:@escaping()->Void,onFile:@escaping(Bool,String)->Void) {
        _value=State(initialValue:initial); self.onSave=onSave; self.onDelete=onDelete; self.onFile=onFile
    }
    @State private var deleting=false
    // 显隐属于这次编辑。锁定或切换条目时，父视图销毁表单，新表单默认隐藏。
    @State private var passwordVisible=false
    var body: some View {
        Form {
            TextField("标题",text:$value.title)
            if value.kind != "folder" { TextField("网址",text:$value.url) }
            if value.kind=="login" {
                TextField("用户名",text:$value.username)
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
                        #endif
                        Button { passwordVisible.toggle() } label: {
                            Label(passwordVisible ? "隐藏密码":"显示密码",systemImage:passwordVisible ? "eye.slash":"eye")
                                .labelStyle(.iconOnly).frame(minWidth:44,minHeight:44)
                        }
                        .buttonStyle(.borderless).help(passwordVisible ? "隐藏密码":"显示密码")
                    }
                }
            }
            TextField("备注",text:$value.notes,axis:.vertical)
            if !value.item.isEmpty {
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
            }
            HStack { Button("取消") { dismiss() }; Button("保存") { onSave(value) }.disabled(value.title.isEmpty) }
        }.formStyle(.grouped).padding()
        .confirmationDialog("将此条目移到回收站？",isPresented:$deleting) { Button("移到回收站",role:.destructive,action:onDelete) }
    }

    @ViewBuilder private var attachmentActions: some View {
        ForEach(value.attachments.indices,id:\.self) { index in
            if let name=value.attachments[index]["name"] as? String, let id=value.attachments[index]["id"] as? String {
                Menu(name) { Button("导出附件") { onFile(true,id) }; Button("替换附件") { onFile(false,id) } }
            }
        }
        Button("添加附件") { onFile(false,"") }
    }
}
