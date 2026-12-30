// Safari 文件交换只访问用户指定的本地文件。输入、历史备份和写后核对共用大小边界。
import Foundation
import Darwin

/// 输入、输出分开，避免把自己刚导出的文件再次当成浏览器的新数据。
public struct BookmarkExchangeFiles: Sendable {
    private static let limit = 128 * 1024 * 1024
    private static let chunkSize = 256 * 1024
    public let directory: URL
    public init(base: URL, spaceID: UUID) {
        directory = base.appendingPathComponent(spaceID.uuidString.lowercased(), isDirectory: true)
    }
    public var inputDirectory: URL { directory.appendingPathComponent("待导入", isDirectory: true) }
    public var outputDirectory: URL { directory.appendingPathComponent("已导出", isDirectory: true) }
    public func input() throws -> URL {
        let candidates = ["Safari-收藏夹.zip", "Safari-收藏夹.html", "Bookmarks.html"].map { inputDirectory.appendingPathComponent($0) }
        guard let url = candidates.first(where: { FileManager.default.fileExists(atPath: $0.path) }) else {
            throw PBError.invalid("固定位置没有书签文件，请选择一次来源文件。")
        }
        return url
    }
    /// 预览和摘要来自同一份完整输入。
    public static func read(_ url: URL) throws -> (ImportPreview, String) {
        let (data, digest) = try readData(url)
        return (try SafariBookmarks.preview(data), digest)
    }
    /// 内容未变化时跳过解析，避免历史输入重新覆盖已同步的修改。
    public static func readIfChanged(_ url: URL, since previous: String?) throws -> (ImportPreview?, String) {
        let (data, digest) = try readData(url)
        return (digest == previous ? nil : try SafariBookmarks.preview(data), digest)
    }
    // 在调用方的访问授权内打开普通文件。原子替换后 URL 可能缓存旧长度，必须核对实际句柄。
    // 不跟随末级符号链接，不因误选命名管道阻塞。文件提供方允许短读，读到 EOF 才确认总量。
    private static func readChunks(_ url: URL, consume: (Data) throws -> Void) throws {
        guard url.isFileURL else { throw PBError.unauthorized }
        let fd = open(url.path, O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC)
        guard fd >= 0 else { throw PBError.unavailable }
        let file = FileHandle(fileDescriptor: fd, closeOnDealloc: true)
        defer { try? file.close() }
        var info = stat()
        guard fstat(fd, &info) == 0, (info.st_mode & mode_t(S_IFMT)) == mode_t(S_IFREG),
              info.st_size >= 0, info.st_size <= Int64(limit) else {
            throw PBError.invalid("书签文件不是普通文件，或超过大小上限。")
        }
        var remaining = Int(info.st_size)
        while let block = try file.read(upToCount: min(chunkSize, remaining + 1)), !block.isEmpty {
            guard block.count <= remaining else { throw PBError.conflict }
            try consume(block)
            remaining -= block.count
        }
        guard remaining == 0 else { throw PBError.conflict }
    }

    private static func readData(_ url: URL) throws -> (Data, String) {
        let access = url.startAccessingSecurityScopedResource()
        defer { if access { url.stopAccessingSecurityScopedResource() } }
        var data = Data()
        try readChunks(url) { data.append($0) }
        return (data, Crypto.digest(data))
    }
    public func output(_ name: String) -> URL { outputDirectory.appendingPathComponent(name) }

    /// 输出也要能作为下次交换的输入。相同内容不重写，替换前先保存旧版。
    public static func write(_ data: Data, to url: URL) throws {
        guard data.count <= limit else { throw PBError.invalid("导出的书签文件超过 128 MiB。") }
        let access = url.startAccessingSecurityScopedResource()
        defer { if access { url.stopAccessingSecurityScopedResource() } }
        // 已选路径失效时交回选择窗口，不追随重定向覆盖其他文件。
        guard url.isFileURL, url.standardizedFileURL.resolvingSymlinksInPath().path == url.standardizedFileURL.path else { throw PBError.unauthorized }
        if FileManager.default.fileExists(atPath: url.path) {
            var previous = Data()
            try readChunks(url) { previous.append($0) }
            if previous == data { return }
            let backup = url.deletingLastPathComponent().appendingPathComponent("历史", isDirectory: true)
                .appendingPathComponent(UUID().uuidString + "-" + url.lastPathComponent)
            try SafeFile.write(previous, to: backup)
        }
        try SafeFile.write(data, to: url)
        // 写后逐块比较，不再为核对分配第二份完整输出。Data 切片不保证从零开始。
        var cursor = data.startIndex
        try readChunks(url) { block in
            guard block.count <= data.endIndex - cursor,
                  data[cursor..<(cursor + block.count)] == block else { throw PBError.damaged }
            cursor += block.count
        }
        guard cursor == data.endIndex else { throw PBError.damaged }
    }
}
