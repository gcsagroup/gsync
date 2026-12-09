// macOS 的已配对浏览器复用原生消息桥；收藏与密码分开授权，填充仍需会话内确认。
#if os(macOS)
import SwiftUI
import PBsyncCore

struct UnifiedPairing: View {
    @ObservedObject var bridge:AppModel
    @Environment(\.dismiss) var dismiss
    var body: some View {
        Form {
            Toggle("授权收藏夹",isOn:grant(.bookmarks))
            Toggle("授权网站凭据",isOn:grant(.vault))
            Button("生成配对密钥") { bridge.pairBrowser() }.disabled(!bridge.pairableSpacesUnlocked)
            if !bridge.bridgeToken.isEmpty {
                Button("复制配对密钥") { bridge.copy(bridge.bridgeToken) }.disabled(!bridge.canCopyBridgeToken)
                Button("撤销配对",role:.destructive) { bridge.revokeBrowsers() }
            }
            if let error=bridge.error { Text(error) }
            Button("完成") { dismiss() }
        }.formStyle(.grouped).padding()
    }
    private func grant(_ kind:SpaceKind)->Binding<Bool> {
        let id=bridge.entries.first{$0.kind==kind}?.id
        return Binding(get:{ id != nil && (kind == .bookmarks ? bridge.bridgeBookmarkID:bridge.bridgeVaultID)==id },
                       set:{ enabled in if kind == .bookmarks { bridge.bridgeBookmarkID=enabled ? id:nil }
                             else { bridge.bridgeVaultID=enabled ? id:nil } })
    }
}
struct UnifiedApproval: View {
    @ObservedObject var bridge:AppModel
    var body: some View {
        Color.clear.frame(width:0,height:0).sheet(item:$bridge.pendingCredential) { approval in
            CredentialApprovalView(approval:approval).environmentObject(bridge)
        }
    }
}
#endif
