// Apple 主应用在每个窗口内显示统一保险库，进入后台或系统会话锁定时释放解锁状态。
import SwiftUI
import PBsyncCore
#if os(macOS)
import AppKit
#endif

let pbsyncAccent = Color(red: 0.05, green: 0.48, blue: 0.43)

@main struct PBsyncApplication: App {
    @StateObject private var model = UnifiedVaultModel()
    @Environment(\.scenePhase) private var phase
    var body: some Scene {
        WindowGroup {
            UnifiedVaultView(model:model)
                .tint(pbsyncAccent)
                #if os(iOS)
                // 在解锁后创建导航栈之前设置返回图标。
                .onAppear { MobileActionIcon.installBackIndicator() }
                #endif
                .onChange(of:phase) { _,phase in if phase == .background { model.lock() } }
                #if os(macOS)
                .onReceive(DistributedNotificationCenter.default().publisher(for:Notification.Name("com.apple.screenIsLocked"))) { _ in model.lock() }
                .onReceive(NSWorkspace.shared.notificationCenter.publisher(for:NSWorkspace.willSleepNotification)) { _ in model.lock() }
                .onReceive(NSWorkspace.shared.notificationCenter.publisher(for:NSWorkspace.sessionDidResignActiveNotification)) { _ in model.lock() }
                #endif
        }
        #if os(macOS)
        .defaultSize(width:1000,height:720)
        .commands { CommandGroup(replacing:.newItem) { Button("锁定保险库") { model.lock() }.keyboardShortcut("l",modifiers:[.command,.shift]) } }
        #endif
    }
}
