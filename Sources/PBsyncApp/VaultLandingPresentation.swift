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
                name = "服务器上的保险库"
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
    static func message(for error: Error, fallback: String = "操作未完成，请检查文件、网络或主密码。") -> String {
        #if os(macOS)
        if let failure = error as? DesktopVaultServer.Failure { return failure.rawValue }
        #endif
        if let cocoa = error as? CocoaError, cocoa.code == .fileReadNoPermission {
            return "无法访问文件，请重新选择保险库或允许访问所在文件夹。"
        }
        if let failure = error as? PBError {
            switch failure {
            case .invalid(let reason):
                switch reason {
                case "无法解锁，请核对主密码或恢复密钥。", "目标已存在，请更换文件名或保存位置。",
                     "无法保存保险库，请检查目录权限和可用空间。", "请选择 Gsync 保险库文件。",
                     "与服务器的连接已中断。", "请输入主密码。",
                     "请输入完整的服务器地址，包含 https:// 或 http://。", "HTTP 仅支持局域网 IP 地址，其他地址请使用 HTTPS。",
                     "请输入以 https:// 开头的服务器地址。", "无法确认目录为空，请检查服务器地址和访问权限。",
                     "本机生物识别解锁不可用。请使用主密码或恢复密钥。",
                     "文件授权已失效，请重新选择保险库。", "请选择保险库文件所在的文件夹。":
                    return reason
                case "无法打开远端保险库，请检查地址和访问凭据。":
                    return "无法打开保险库，请检查服务器地址、用户名和密码。"
                case "远端目录已有保险库或无法访问。":
                    return "这个文件夹已有保险库，或你没有访问权限。"
                case "此目录已有保险库，请解锁。":
                    return "这个文件夹已有保险库，请直接解锁。"
                case "主密码错误或远端块认证失败。":
                    return "请检查主密码或恢复密钥。服务器上的文件也可能已损坏。"
                case "保险库文件不存在或不完整。":
                    return "无法读取保险库，请检查文件是否完整或已下载。"
                default: break
                }
            case .wrongSecret: return "无法解锁，请核对主密码或恢复密钥。"
            case .unauthorized: return "无法访问保险库，请重新选择文件或登录服务器。"
            case .conflict: return "内容已在别处更改，请刷新后再试。"
            case .unsupported: return "暂不支持这项操作，未保存任何改动。"
            default: return failure.localizedDescription
            }
        }
        return fallback
    }
}

/// 仅在解锁后解释同步、编辑和备份错误。未知诊断沿用锁屏的安全提示，不能泄露地址或路径。
enum MobileVaultFeedback {
    static func message(for error: Error, fallback: String = "操作未完成，请稍后重试。") -> String {
        guard let failure = error as? PBError, case .invalid(let reason) = failure else {
            return VaultLandingFeedback.message(for: error, fallback: fallback)
        }
        switch reason {
        case "同步目录已变化，请返回重新检查。":
            return "文件夹内容已更改，请返回上一步重新连接。"
        case "请选择空目录或存有同一保险库的目录。", "该目录属于其他保险库，请更换目录。":
            return "请选择空文件夹，或选择存有同一个保险库的文件夹。"
        case "请输入解锁凭据。": return "请输入主密码或恢复密钥。"
        case "此条目只支持查看。": return "这条记录只能查看。"
        case "条目不存在。": return "这条记录已不存在。"
        case "收藏不可移动。": return "这条收藏不能移动。"
        case "读取期间收藏已变化。", "收藏已变化，请重新整理。":
            return "收藏已更改，请刷新后重新整理。"
        case "远端版本已回退，请检查同步目录。", "远端版本已回退或超限。":
            return "服务器上的版本可能比上次更旧，请检查同步文件夹。"
        case "服务未提供强 ETag，此保险库只读。", "服务拒绝写入条件探针。",
             "服务器未阻止覆盖已有文件，无法安全写入。", "服务器未拒绝过期版本，无法安全写入。":
            return "无法确认能否安全保存改动，暂时只能查看。"
        case "远端保险库身份或密钥代次已变化。", "同步会话不可用。":
            return "同步信息已更改，请重新连接服务器。"
        case "远端对象上传失败。", "远端正在被持续修改，请稍后重试。":
            return "未能保存到服务器，请稍后重试。"
        case "清单发布失败，远端修改尚未确认。", "恢复清单回执未确认，请重新连接目标核对。":
            return "无法确认改动是否已保存，请重新连接后检查。"
        case "远端保险库有新改动，将重新同步。", "本地保险库有新改动，将重新同步。":
            return "检测到新改动，将重新同步。"
        case "保险库事务失败，请检查文件权限、可用空间和锁状态。", "保险库读写失败，当前修改尚未提交。":
            return "无法保存，请检查是否允许写入、空间是否足够，或文件是否正在使用。"
        case "备份缺少条目的当前修订。", "备份缺少父修订。", "备份缺少当前条目。",
             "备份数据库完整性检查失败。", "备份缺少当前修订。", "备份的父修订缺失。":
            return "备份不完整，请检查备份文件。"
        case "备份目标与已打开保险库相同。": return "请换一个文件保存备份，避免覆盖正在使用的保险库。"
        case "读取期间保险库已变化，请刷新目录。", "条目已变化或不能修改。", "目标目录已变化。":
            return "内容已更改，请刷新后再试。"
        case "请选择有效目录。": return "请重新选择文件夹。"
        case "请先移出或删除目录中的条目。": return "请先移出或删除文件夹里的内容。"
        case "条目已变化，请重新打开附件。": return "内容已更改，请重新打开附件。"
        case "此版本无法启用生物识别，请使用主密码或恢复密钥。", "无法保存生物识别设置，请稍后重试。",
             "请输入有效标题。", "附件不存在或数量已达上限。", "附件不存在。", "每个附件不能超过 10 MB。",
             "附件名称无效或过长，请重新选择。", "附件内容已变化，请移除后重新选择。",
             "上次修改已保存，请刷新后再试。", "上次保存待确认，请先重试原操作。",
             "保险库已被修改，请刷新后重试。", "条目已被修改，请重新打开后再保存。",
             "请检查服务器地址和访问权限。", "仅本地保险库可开启同步。", "保险库已锁定。":
            return reason
        default: return VaultLandingFeedback.message(for: error, fallback: fallback)
        }
    }
}
