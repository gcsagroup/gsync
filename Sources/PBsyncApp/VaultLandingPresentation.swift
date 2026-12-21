// Apple 两端锁屏的展示规则。展示文本不可用于打开文件、保存位置或发送服务器请求。
import Foundation
import PBsyncCore

/// 先核对本地位置再显示解锁框，防止启动时闪现失效记录。远端只在用户提交凭据后连接。
enum MobileVaultDestination: Equatable {
    case welcome
    case checking
    case unlock(VaultLocation)

    init(target: VaultLocation?, verified: VaultLocation?) {
        guard let target else {
            self = .welcome
            return
        }
        self = target.remote || target == verified ? .unlock(target) : .checking
    }
}

/// 首屏仅按安全区内的可用空间排版。大字号优先保留入口说明，宽屏限制内容行宽。
struct MobileVaultLayout {
    static let minimumRowWidth: CGFloat = 580
    static let maximumWidth: CGFloat = 800
    let width: CGFloat

    var inset: CGFloat { width < 360 ? 16 : 24 }

    /// 只分配高屏的部分余量，软键盘压缩窗口时让出间距，避免快捷操作被挤到屏幕外。
    static func unlockExtraHeight(available: CGFloat) -> CGFloat {
        min(56, max(0, (available - 680) / 4))
    }

    func usesColumns(scaledMinimum: CGFloat, accessibility: Bool) -> Bool {
        let available = min(Self.maximumWidth, width - 2 * inset)
        return !accessibility && available >= max(Self.minimumRowWidth, scaledMinimum)
    }
}

struct MobileVaultLabel: Equatable {
    let name: String
    let source: String

    /// 本地只取末级文件名。服务器仅展示目录名和主机，不暴露用户信息、查询参数或完整 URL。
    init(_ location: VaultLocation) {
        if location.remote {
            guard let url = URL(string: location.display), let host = url.host, !host.isEmpty else {
                name = "远端保险库"
                source = "服务器"
                return
            }
            let server = host + (url.port.map { ":" + String($0) } ?? "")
            let directory = url.lastPathComponent
            // 常用服务入口只显示主机名，实际连接和凭据查找仍使用原地址。
            if directory.isEmpty || directory.contains("/") || ["dav", "webdav"].contains(directory.lowercased()) {
                name = server
                source = "服务器"
            } else {
                name = directory
                source = "服务器 · " + server
            }
        } else {
            let file = ((location.child ?? location.display) as NSString).lastPathComponent
            let title = file.lowercased().hasSuffix(".gsync") ? String(file.dropLast(6)) : ""
            name = title.trimmingCharacters(in: .whitespacesAndNewlines).isEmpty ? "已选文件" : title
            source = "本地保险库"
        }
    }
}

/// 提供方异常及原生层的 invalid 可能含路径和服务器诊断。锁屏仅允许固定的可操作提示。
enum VaultLandingFeedback {
    static func message(for error: Error) -> String {
        #if os(macOS)
        if let failure = error as? DesktopVaultServer.Failure { return failure.rawValue }
        #endif
        if let cocoa = error as? CocoaError, cocoa.code == .fileReadNoPermission {
            return "无法访问文件，请重新选择保险库或授权所在目录。"
        }
        if let failure = error as? PBError {
            switch failure {
            case .invalid(let reason):
                switch reason {
                case "无法解锁，请核对主密码或恢复密钥。", "目标已存在，请更换文件名或保存位置。",
                     "无法保存保险库，请检查目录权限和可用空间。", "请选择 Gsync 保险库文件。",
                     "无法打开远端保险库，请检查地址和访问凭据。", "远端目录已有保险库或无法访问。",
                     "此目录已有保险库，请解锁。", "与服务器的连接已中断。",
                     "请输入以 https:// 开头的服务器地址。", "无法确认目录为空，请检查服务器地址和访问权限。",
                     "本机生物识别解锁不可用。请使用主密码或恢复密钥。",
                     "文件授权已失效，请重新选择保险库。", "请选择所示保险库的父目录。":
                    return reason
                case "保险库文件不存在或不完整。":
                    return "无法读取保险库，请检查文件是否完整或已下载。"
                default: break
                }
            default: return failure.localizedDescription
            }
        }
        return "操作未完成，请检查文件权限、网络连接或解锁凭据。"
    }
}
