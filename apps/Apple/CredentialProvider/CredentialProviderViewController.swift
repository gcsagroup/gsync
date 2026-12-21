// 系统自动填充只能展示本次请求匹配的账号，错误提示不包含原始网站响应或文件路径。
import AuthenticationServices
import SwiftUI
import PBsyncCore
#if os(macOS)
import AppKit
#else
import UIKit
#endif

@MainActor final class ProviderModel: ObservableObject {
    @Published var location: VaultLocation?
    @Published var user=""
    @Published var access=""
    private var session: UnifiedVaultSession?
    private var store: UnifiedFeatureStore?
    @Published var selectedID: UUID?
    @Published var password = ""
    @Published var state: SpaceState?
    @Published var error: String?
    @Published var busy = false
    @Published var services: [ASCredentialServiceIdentifier] = []
    @Published var registration: ASPasskeyCredentialRequest?
    @Published var assertion: ASPasskeyCredentialRequest?
    @Published var parameters: ASPasskeyCredentialRequestParameters?
    @Published var requestedRecord: String?
    @Published var oneTimeCode = false
    private var generation = UUID()
    weak var controller: CredentialProviderViewController?
    var items: [Item] {
        guard let state else { return [] }
        return state.items.filter { item in
            if let record = requestedRecord {
                guard let vault = selectedID, record == vault.uuidString.lowercased()+":"+item.id.uuidString.lowercased() else { return false }
            }
            if item.kind == .passkey {
                guard let data = item.sourceData["pbsync.passkey.v1"], let material = try? Coding.decode(PasskeyMaterial.self, from: data) else { return false }
                if let identity = assertion?.credentialIdentity as? ASPasskeyCredentialIdentity {
                    return material.relyingParty == identity.relyingPartyIdentifier.lowercased() && material.credentialID == identity.credentialID
                }
                if let parameters {
                    return material.relyingParty == parameters.relyingPartyIdentifier.lowercased() && (parameters.allowedCredentials.isEmpty || parameters.allowedCredentials.contains(material.credentialID))
                }
                return false
            }
            guard item.kind == .login || (oneTimeCode && item.kind == .totp) else { return false }
            if oneTimeCode && item.fields["totp"] == nil { return false }
            // 系统没有提供可验证的服务身份时不猜测目标。
            return services.contains { service in
                service.type == .URL ? CredentialPolicy.matches(item: item, pageURL: service.identifier) : CredentialPolicy.matchesDomain(item: item, domain: service.identifier)
            }
        }
    }
    func load() { location=VaultLocation.recent }
    /// 登录请求按系统指定的 HTTPS 来源定位；没有可验证的来源时返回空结果。
    private func candidates(_ store:UnifiedFeatureStore) async throws -> SpaceState {
        if registration != nil || assertion != nil || parameters != nil || oneTimeCode { return try await store.snapshot() }
        var revisions:[UUID:Revision]=[:]
        let origins=Set(services.compactMap { service in
            CredentialPolicy.origin(service.type == .URL ? service.identifier:"https://"+service.identifier)
        })
        for origin in origins {
            let matched=try await store.siteState(origin)
            for row in matched.revisions { revisions[row.id]=row }
        }
        return SpaceState(name:"保险库",kind:.vault,revisions:Array(revisions.values))
    }
    /// 系统弹窗只显示可操作的固定提示，不能将原生错误、网站响应或登录信息带入窗口。
    func show(_ error: Error) {
        guard let failure = error as? PBError else {
            self.error = "操作未完成，请重试。"
            return
        }
        switch failure {
        case .wrongSecret, .invalid("无法解锁，请核对主密码或恢复密钥。"), .invalid("主密码错误或远端块认证失败。"):
            self.error = "无法解锁，请检查保险库主密码。"
        case .invalid("无法打开远端保险库，请检查地址和访问凭据。"), .unauthorized:
            self.error = "无法访问保险库，请先在主应用中重新打开它。"
        case .invalid("此账号已有通行密钥，无需重复创建。"):
            self.error = failure.localizedDescription
        case .unsupported:
            self.error = "暂不支持这个网站或应用的请求。"
        default:
            self.error = "操作未完成，请在主应用中确认保险库可以正常打开。"
        }
    }
    func unlock() async {
        guard let location, !busy else { return }
        busy=true; defer { busy=false; password=""; access="" }
        let epoch=generation
        do {
            let opened=try await location.open(password:password,user:user,access:access)
            let source=UnifiedFeatureStore(session:opened,bookmarks:false), id=try await source.identity()
            let snapshot=try await candidates(source)
            guard generation==epoch else { await opened.lock(); return }
            session=opened; store=source; selectedID=id; state=snapshot
            // 远端凭据只在本次系统填充请求中提供，系统持久建议索引不得建立远端副本。
            if location.remote { return }
            let identities: [any ASCredentialIdentity] = (state?.items ?? []).flatMap { item -> [any ASCredentialIdentity] in
                if item.kind == .login {
                    return item.urls.compactMap { url in
                        guard let origin = CredentialPolicy.origin(url) else { return nil }
                        return ASPasswordCredentialIdentity(serviceIdentifier: ASCredentialServiceIdentifier(identifier: origin, type: .URL), user: item.fields["username"] ?? "", recordIdentifier: id.uuidString.lowercased() + ":" + item.id.uuidString.lowercased())
                    }
                }
                if item.kind == .passkey, let data = item.sourceData["pbsync.passkey.v1"], let material = try? Coding.decode(PasskeyMaterial.self, from: data) {
                    return [ASPasskeyCredentialIdentity(relyingPartyIdentifier: material.relyingParty, userName: material.userName, credentialID: material.credentialID, userHandle: material.userHandle, recordIdentifier: id.uuidString.lowercased() + ":" + item.id.uuidString.lowercased())]
                }
                return []
            }
            ASCredentialIdentityStore.shared.saveCredentialIdentities(identities) { _, _ in }
        } catch { show(error) }
    }
    func select(_ item: Item) async {
        guard let store, let controller else { return }
        do {
            let epoch = generation
            let snapshot = try await candidates(store)
            guard epoch == generation else { return }
            state = snapshot
            guard let item = items.first(where: { $0.id == item.id }) else { throw PBError.unauthorized }
            if item.kind == .passkey {
                guard let data = item.sourceData["pbsync.passkey.v1"] else { throw PBError.damaged }
                let material = try Coding.decode(PasskeyMaterial.self, from: data)
                guard let hash = assertion?.clientDataHash ?? parameters?.clientDataHash else { throw PBError.unauthorized }
                let response = try material.assertion(clientDataHash: hash)
                let credential = ASPasskeyAssertionCredential(userHandle: material.userHandle, relyingParty: material.relyingParty, signature: response.signature, clientDataHash: hash, authenticatorData: response.authenticatorData, credentialID: material.credentialID)
                controller.extensionContext.completeAssertionRequest(using: credential, completionHandler: nil)
            } else if oneTimeCode {
                guard let seed = item.fields["totp"] else { throw PBError.damaged }
                let config = try seed.hasPrefix("otpauth:") ? OTPConfiguration(uri: seed) : OTPConfiguration(secret: seed)
                if #available(macOS 15, iOS 18, *) { controller.extensionContext.completeOneTimeCodeRequest(using: ASOneTimeCodeCredential(code: try config.code()), completionHandler: nil) }
                else { throw PBError.unsupported }
            } else {
                controller.extensionContext.completeRequest(withSelectedCredential: ASPasswordCredential(user: item.fields["username"] ?? "", password: item.fields["password"] ?? ""), completionHandler: nil)
            }
            invalidate()
        } catch { show(error) }
    }
    func register() async {
        guard let request = registration, let identity = request.credentialIdentity as? ASPasskeyCredentialIdentity,
              let store, state != nil else { return }
        do {
            guard request.clientDataHash.count == 32, request.supportedAlgorithms.contains(where: { $0.rawValue == -7 }) else { throw PBError.unsupported }
            if #available(macOS 15, iOS 18, *), let excluded = request.excludedCredentials {
                for item in state?.items ?? [] {
                    if let data = item.sourceData["pbsync.passkey.v1"], let existing = try? Coding.decode(PasskeyMaterial.self, from: data), existing.relyingParty == identity.relyingPartyIdentifier.lowercased(), excluded.contains(where: { $0.credentialID == existing.credentialID }) { throw PBError.invalid("此账号已有通行密钥，无需重复创建。") }
                }
            }
            let material = try PasskeyMaterial(relyingParty: identity.relyingPartyIdentifier, userName: identity.userName, userHandle: identity.userHandle)
            let response = try material.registration()
            let epoch = generation
            try await store.save(material.item())
            guard epoch == generation else { return }
            let credential = ASPasskeyRegistrationCredential(relyingParty: material.relyingParty, clientDataHash: request.clientDataHash, credentialID: material.credentialID, attestationObject: response.attestationObject)
            controller?.extensionContext.completeRegistrationRequest(using: credential, completionHandler: nil)
            invalidate()
        } catch { show(error) }
    }
    func invalidate() {
        generation = UUID(); state = nil; password = ""; registration = nil; assertion = nil
        parameters = nil; requestedRecord = nil; services = []; oneTimeCode = false; error = nil
        let active=session; session=nil; store=nil; selectedID=nil; access=""
        Task { await active?.lock() }
    }
    func cancel() { invalidate(); controller?.extensionContext.cancelRequest(withError: NSError(domain: ASExtensionErrorDomain, code: ASExtensionError.userCanceled.rawValue)) }
}

struct ProviderView: View {
    @ObservedObject var model: ProviderModel
    var body: some View {
        VStack(alignment: .leading, spacing: 18) {
            Label("PB Sync · 安全填充", systemImage: "lock.shield").font(.title2.bold())
            if let registration = model.registration, let identity = registration.credentialIdentity as? ASPasskeyCredentialIdentity {
                Text("为 \(identity.relyingPartyIdentifier) 创建通行密钥").font(.headline)
                Text(identity.userName).foregroundStyle(.secondary)
            } else { Text(model.services.map(\.identifier).joined(separator: "、")).font(.callout).foregroundStyle(.secondary) }
            if model.state == nil {
                if let location=model.location {
                    Text(location.display).font(.caption).textSelection(.enabled)
                    if location.remote {
                        TextField("用户名",text:$model.user)
                        SecureField("登录密码",text:$model.access)
                    }
                }
                SecureField("保险库主密码", text: $model.password).textFieldStyle(.roundedBorder).onSubmit { Task { await model.unlock() } }
                Button("解锁并核对网站") { Task { await model.unlock() } }.buttonStyle(.borderedProminent).disabled(model.password.isEmpty || model.busy)
                if model.location == nil { Text("请先在主应用中打开或新建保险库，再试一次。").font(.caption) }
            } else if model.registration != nil { Button("确认创建通行密钥") { Task { await model.register() } }.buttonStyle(.borderedProminent) }
            else {
                if model.items.isEmpty { Text("未找到与当前网站或应用匹配的账号。为保护账号安全，已停止自动填充。").foregroundStyle(.secondary) }
                List(model.items) { item in Button { Task { await model.select(item) } } label: { VStack(alignment: .leading) { Text(item.title); Text(item.fields["username"] ?? item.kind.label).font(.caption).foregroundStyle(.secondary) } } }
            }
            if let error = model.error { Text(error).foregroundStyle(.red).font(.callout) }
            Spacer();Button("取消") { model.cancel() }
        }.padding(24).frame(minWidth: 320, minHeight: 400)
    }
}

@MainActor final class CredentialProviderViewController: ASCredentialProviderViewController {
    private let model = ProviderModel()
    override func viewDidLoad() {
        super.viewDidLoad(); model.controller = self; model.load()
        #if os(macOS)
        view = NSHostingView(rootView: ProviderView(model: model))
        #else
        let host = UIHostingController(rootView: ProviderView(model: model));addChild(host)
        host.view.translatesAutoresizingMaskIntoConstraints = false;view.addSubview(host.view)
        NSLayoutConstraint.activate([host.view.leadingAnchor.constraint(equalTo: view.leadingAnchor),host.view.trailingAnchor.constraint(equalTo: view.trailingAnchor),host.view.topAnchor.constraint(equalTo: view.topAnchor),host.view.bottomAnchor.constraint(equalTo: view.bottomAnchor)])
        host.didMove(toParent: self)
        #endif
    }
    #if os(macOS)
    override func viewDidDisappear() { super.viewDidDisappear(); model.invalidate() }
    #else
    override func viewDidDisappear(_ animated: Bool) { super.viewDidDisappear(animated); model.invalidate() }
    #endif
    override func prepareCredentialList(for serviceIdentifiers: [ASCredentialServiceIdentifier]) { model.services = serviceIdentifiers }
    override func prepareCredentialList(for serviceIdentifiers: [ASCredentialServiceIdentifier], requestParameters: ASPasskeyCredentialRequestParameters) { model.services = serviceIdentifiers; model.parameters = requestParameters }
    override func provideCredentialWithoutUserInteraction(for credentialRequest: any ASCredentialRequest) { extensionContext.cancelRequest(withError: NSError(domain: ASExtensionErrorDomain, code: ASExtensionError.userInteractionRequired.rawValue)) }
    override func prepareInterfaceToProvideCredential(for credentialRequest: any ASCredentialRequest) {
        model.requestedRecord = credentialRequest.credentialIdentity.recordIdentifier
        if let password = credentialRequest.credentialIdentity as? ASPasswordCredentialIdentity { model.services = [password.serviceIdentifier] }
        if let request = credentialRequest as? ASPasskeyCredentialRequest { model.assertion = request }
    }
    override func prepareInterface(forPasskeyRegistration registrationRequest: any ASCredentialRequest) {
        guard let request = registrationRequest as? ASPasskeyCredentialRequest else { extensionContext.cancelRequest(withError: NSError(domain: ASExtensionErrorDomain, code: ASExtensionError.failed.rawValue)); return }
        model.registration = request
    }
    @available(macOS 15, iOS 18, *)
    override func prepareOneTimeCodeCredentialList(for serviceIdentifiers: [ASCredentialServiceIdentifier]) { model.services = serviceIdentifiers; model.oneTimeCode = true }
    override func prepareInterfaceForExtensionConfiguration() { extensionContext.completeExtensionConfigurationRequest() }
}
