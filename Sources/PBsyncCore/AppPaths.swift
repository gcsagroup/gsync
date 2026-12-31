// Apple 主程序、命令行和凭据扩展共享的配置目录、设备身份与本地空间清单。
import Foundation
import Darwin

// 只有明确不存在的文件才能按首次启动处理。直接核对打开的句柄，避免权限错误、
// 断开的符号链接或损坏的文件被当成空配置再覆盖。目录锁负责协调写入端。
private func readMetadata(_ url: URL, exactSize: Int? = nil) throws -> Data? {
    guard url.isFileURL else { throw PBError.unauthorized }
    let fd = open(url.path, O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC)
    guard fd >= 0 else {
        if errno == ENOENT { return nil }
        throw PBError.unavailable
    }
    let handle = FileHandle(fileDescriptor: fd, closeOnDealloc: true)
    defer { try? handle.close() }
    var info = stat()
    guard fstat(fd, &info) == 0 else { throw PBError.unavailable }
    guard (info.st_mode & mode_t(S_IFMT)) == mode_t(S_IFREG), info.st_size > 0 else { throw PBError.damaged }
    if let exactSize, info.st_size != Int64(exactSize) { throw PBError.damaged }
    guard let data = try handle.readToEnd(), Int64(data.count) == info.st_size else { throw PBError.damaged }
    return data
}

/// 配置位置只取自本机启动参数、已授权共享容器或应用支持目录。
public enum AppPaths {
    public static let group = "group.com.gcsa.pbsync"
    /// 创建并返回当前进程使用的私有配置目录。
    public static func root() throws -> URL {
        #if os(macOS)
        let args = ProcessInfo.processInfo.arguments
        if let index = args.firstIndex(of: "--profile"), args.count > index + 1 {
            let url = URL(fileURLWithPath: args[index + 1], isDirectory: true)
            try SafeFile.privateDirectory(url); return url
        }
        #endif
        if Bundle.main.object(forInfoDictionaryKey: "PBsyncSharedContainer") as? Bool == true {
            guard let url = FileManager.default.containerURL(forSecurityApplicationGroupIdentifier: group) else { throw PBError.invalid("共享容器尚未获签名授权，无法启用系统凭据提供器。") }
            let root = url.appendingPathComponent("PBsync", isDirectory: true); try SafeFile.privateDirectory(root); return root
        }
        let root = FileManager.default.urls(for: .applicationSupportDirectory, in: .userDomainMask)[0].appendingPathComponent("GCSA-PBsync", isDirectory: true)
        try SafeFile.privateDirectory(root); return root
    }
    /// 在进程锁内读取或首次创建设备身份。保留原有损坏记录供恢复，不能静默更换同步身份。
    public static func deviceID(at root: URL) throws -> UUID {
        let path = root.appendingPathComponent("device-id")
        return try SafeFile.withLock(at: root.appendingPathComponent(".device-lock")) {
            if let data = try readMetadata(path, exactSize: 36) {
                guard let text = String(data: data, encoding: .utf8), let id = UUID(uuidString: text) else {
                    throw PBError.damaged
                }
                return id
            }
            let id = UUID()
            try SafeFile.write(Data(id.uuidString.utf8), to: path)
            return id
        }
    }
}

/// 本地清单只允许以空间身份命名的同目录文件，不能记录外部路径。
public struct CatalogEntry: Codable, Identifiable, Sendable {
    public var id: UUID
    public var filename: String
    public var kind: SpaceKind
    public init(id: UUID, filename: String, kind: SpaceKind) { self.id = id; self.filename = filename; self.kind = kind }
    fileprivate var validFilename: Bool { filename == id.uuidString.lowercased() + ".gsync" }
}

/// 可由多个进程读取的空间清单，新增条目在锁内校验后整体原子替换。
public enum Catalog {
    /// 无清单时返回空列表。重复身份或不符合约定的文件名使整份清单无效。
    public static func read(at root: URL) throws -> [CatalogEntry] {
        let path = root.appendingPathComponent("catalog.json")
        guard let data = try readMetadata(path) else { return [] }
        let entries = try Coding.decode([CatalogEntry].self, from: data)
        var seen = Set<UUID>()
        for entry in entries {
            guard entry.validFilename, seen.insert(entry.id).inserted else { throw PBError.damaged }
        }
        return entries
    }
    /// 写前执行与读取相同的文件名校验，避免成功添加后整份清单无法再次打开。
    public static func add(_ entry: CatalogEntry, at root: URL) throws {
        guard entry.validFilename else { throw PBError.invalid("空间文件名与身份不符。") }
        try SafeFile.withLock(at: root.appendingPathComponent(".catalog-lock")) {
            var entries = try read(at: root)
            guard !entries.contains(where: { $0.id == entry.id }) else { throw PBError.conflict }
            entries.append(entry)
            try SafeFile.write(Coding.encode(entries), to: root.appendingPathComponent("catalog.json"))
        }
    }
}
