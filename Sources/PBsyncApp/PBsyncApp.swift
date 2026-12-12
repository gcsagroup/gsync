import SwiftUI
import PBsyncCore
#if os(macOS)
import AppKit
#endif

let pbsyncAccent = Color(red: 0.05, green: 0.48, blue: 0.43)

/// 两种格式各自管理密码和会话。扩展始终连接同一套接字，请求交给当前打开的工作区。
@MainActor final class ApplicationWorkspace: ObservableObject {
    enum Mode {
        case unified(UnifiedVaultModel)
        case legacy(AppModel)
    }

    @Published private(set) var mode: Mode
    #if os(macOS)
    private var server: NativeBridgeServer?
    private var bridge: AppModel {
        switch mode {
        case .unified(let vault): return vault.bridge
        case .legacy(let spaces): return spaces
        }
    }
    #endif

    init() {
        let args = CommandLine.arguments
        if args.contains("--profile") || args.contains("--unlock-bookmarks-stdin") {
            mode = .legacy(AppModel(startBrowserBridge: false))
        } else {
            mode = .unified(UnifiedVaultModel(startBrowserBridge: false))
        }
        #if os(macOS)
        let listener = NativeBridgeServer(root: bridge.root) { [weak self] bytes in
            guard let self else { return Data() }
            return await self.bridge.handleBridge(bytes)
        }
        do {
            try listener.start()
            server = listener
            restoreAuthorization()
        } catch { bridge.report(error) }
        if case .legacy(let model) = mode { model.unlockBookmarkFromStandardInput() }
        #endif
    }

    #if os(macOS)
    private func restoreAuthorization() {
        let target = bridge
        Task { await target.restoreBrowserAuthorization(interactive: false) }
    }
    #endif

    func openLegacy() {
        guard case .unified(let vault) = mode else { return }
        vault.lock()
        mode = .legacy(AppModel(startBrowserBridge: false))
        #if os(macOS)
        restoreAuthorization()
        #endif
    }

    func openUnified() async {
        guard case .legacy(let spaces) = mode else { return }
        await spaces.lockAll()
        guard case .legacy(let active) = mode, active === spaces else { return }
        mode = .unified(UnifiedVaultModel(startBrowserBridge: false))
        #if os(macOS)
        restoreAuthorization()
        #endif
    }

    func lock() {
        switch mode {
        case .unified(let vault): vault.lock()
        case .legacy(let spaces): Task { await spaces.lockAll() }
        }
    }
}

private struct LegacyWorkspaceView: View {
    @ObservedObject var model: AppModel
    let openUnified: () -> Void
    @Environment(\.scenePhase) private var phase

    var body: some View {
        MainView(openUnified: openUnified).id(model.sensitivePresentationID).environmentObject(model)
            .onChange(of: phase) { _, newPhase in
                if newPhase == .background { Task { await model.lockForInactivity() } }
                else if newPhase == .active { model.touch(); model.resumeSync() }
            }
            .task(id: phase) {
                while !Task.isCancelled {
                    try? await Task.sleep(nanoseconds: 30_000_000_000)
                    guard !Task.isCancelled else { return }
                    await model.checkIdle()
                    #if os(macOS)
                    if phase == .background { model.pollBookmarkFiles() }
                    else { model.pollSync() }
                    #else
                    if phase != .background { model.pollSync() }
                    #endif
                }
            }
    }
}

@main struct PBsyncApplication: App {
    @StateObject private var workspace = ApplicationWorkspace()
    @Environment(\.scenePhase) private var phase

    var body: some Scene {
        WindowGroup {
            Group {
                switch workspace.mode {
                case .unified(let vault):
                    UnifiedVaultView(model: vault, openLegacy: workspace.openLegacy)
                        .onChange(of: phase) { _, newPhase in
                            if newPhase == .background { vault.lock() }
                        }
                case .legacy(let spaces):
                    LegacyWorkspaceView(model: spaces) { Task { await workspace.openUnified() } }
                }
            }
            .tint(pbsyncAccent)
            #if os(macOS)
            .onReceive(DistributedNotificationCenter.default().publisher(for: Notification.Name("com.apple.screenIsLocked"))) { _ in workspace.lock() }
            .onReceive(NSWorkspace.shared.notificationCenter.publisher(for: NSWorkspace.willSleepNotification)) { _ in workspace.lock() }
            .onReceive(NSWorkspace.shared.notificationCenter.publisher(for: NSWorkspace.sessionDidResignActiveNotification)) { _ in workspace.lock() }
            #endif
        }
        #if os(macOS)
        .defaultSize(width: 1180, height: 780)
        .commands {
            CommandGroup(replacing: .newItem) {
                Button("锁定保险库") { workspace.lock() }.keyboardShortcut("l", modifiers: [.command, .shift])
            }
        }
        #endif

        #if os(macOS)
        Settings {
            Group {
                switch workspace.mode {
                case .unified(let vault): BookmarkAISettings().environmentObject(vault.bridge)
                case .legacy(let spaces): LegacySettings(model: spaces)
                }
            }
            .tint(pbsyncAccent)
            .frame(minWidth: 520, idealWidth: 580, minHeight: 440)
        }
        #endif
    }
}

#if os(macOS)
private struct LegacySettings: View {
    @ObservedObject var model: AppModel
    var body: some View {
        SettingsView().id(model.sensitivePresentationID).environmentObject(model)
    }
}
#endif
