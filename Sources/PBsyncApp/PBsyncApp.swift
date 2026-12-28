// Apple 主应用的窗口与锁定边界。iOS 仅在主动添加或下载附件的系统面板期间短暂保留解锁会话。
import SwiftUI
import PBsyncCore
#if os(macOS)
import AppKit
#else
import UIKit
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
                .overlay {
                    // 只遮住后台快照，不替换导航栈，以免丢失编辑内容、预览页码和滚动位置。
                    if phase != .active && model.attachmentPicker.id != nil {
                        Color(uiColor: .systemBackground).ignoresSafeArea()
                    }
                }
                .onChange(of: phase) { _, state in
                    model.checkAttachmentPicker(background: state == .background)
                }
                .onReceive(NotificationCenter.default.publisher(for: UIApplication.protectedDataWillBecomeUnavailableNotification)) { _ in
                    model.lock()
                }
                .task(id: model.attachmentPicker.id) {
                    guard let id = model.attachmentPicker.id, let deadline = model.attachmentPicker.deadline else { return }
                    do { try await Task.sleep(until: deadline, clock: .continuous) }
                    catch { return }
                    if model.attachmentPicker.id == id { model.lock() }
                }
                #elseif os(macOS)
                .onChange(of:phase) { _,phase in if phase == .background { model.lock() } }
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
