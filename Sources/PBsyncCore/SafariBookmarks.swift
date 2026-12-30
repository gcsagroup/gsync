// Safari 导出包仅在内存中检查与转换，不将归档路径写入文件系统。
import Foundation
import ZIPFoundation

/// 在普通书签 HTML 和 Safari 的本地化 ZIP 包之间转换，导入只生成预览。
public enum SafariBookmarks {
    private static let maximum = 20 * 1024 * 1024

    /// 按文件头识别唯一的书签页。即使只读其中一页，也要检查其他 HTML 的容量和完整性。
    public static func preview(_ data: Data) throws -> ImportPreview {
        guard data.starts(with:[0x50,0x4b]) else { return try BookmarkHTML.parse(data) }
        guard data.count <= 128*1024*1024 else { throw PBError.invalid("Safari 导出包超过 128 MB。") }
        let archive = try ZIPFoundation.Archive(data:data,accessMode:.read,pathEncoding:.utf8)
        var found: Data?, count = 0, totalHTML = UInt64(0)
        for entry in archive {
            count += 1
            let path = entry.path, components = path.split(separator:"/")
            guard count <= 4096, !path.hasPrefix("/"), !path.contains("\\"), !components.contains(".."),
                  !path.contains("\0"), entry.type != .symlink else { throw PBError.invalid("Safari 导出包包含不安全路径或过多文件。") }
            guard components.last?.lowercased().hasSuffix(".html") == true else { continue }
            // Safari 按系统语言命名文件。以 Netscape 书签文件头区分历史等其他 HTML。
            guard entry.type == .file, entry.uncompressedSize <= maximum else { throw PBError.invalid("收藏夹文件重复或超过大小上限。") }
            totalHTML += entry.uncompressedSize
            guard totalHTML <= 2 * maximum else { throw PBError.invalid("导出包中的 HTML 总大小超限。") }
            if let html = try bookmarkPage(entry, in: archive, alreadyFound: found != nil) {
                found = html
            }
        }
        guard let html = found else { throw PBError.invalid("Safari 导出包中没有可识别的书签 HTML。") }
        return try BookmarkHTML.parse(html)
    }

    // 调用前已限制单项大小。只解压一次，确认不是书签后立即释放已读内容，后续块只核对长度和 CRC。
    private static func bookmarkPage(_ entry: Entry, in archive: ZIPFoundation.Archive, alreadyFound: Bool) throws -> Data? {
        let expected = Int(entry.uncompressedSize)
        var extracted = 0
        var html = Data()
        var recognized: Bool?
        let checksum = try archive.extract(entry) { chunk in
            guard chunk.count <= expected - extracted else { throw PBError.damaged }
            extracted += chunk.count
            guard recognized != false else { return }
            html.append(chunk)
            guard recognized == nil, extracted >= min(256, expected) else { return }
            // 文件头可含 UTF-8 BOM，短页和跨块的文件头沿用同一识别范围。
            let prefix = html.prefix(256)
            let bytes = prefix.dropFirst(prefix.starts(with: [0xef, 0xbb, 0xbf]) ? 3 : 0)
            let header = String(decoding: bytes, as: UTF8.self).trimmingCharacters(in: .whitespacesAndNewlines)
            recognized = header.lowercased().hasPrefix("<!doctype netscape-bookmark-file-1>")
            if recognized == false {
                html = Data()
            } else if alreadyFound {
                throw PBError.invalid("导出包中有多个书签文件，请分别导入。")
            }
        }
        guard checksum == entry.checksum, extracted == expected else { throw PBError.damaged }
        return recognized == true ? html : nil
    }

    /// 只打包一份大小受限的书签 HTML，保持重复导出的二进制内容一致。
    public static func export(_ state: SpaceState) throws -> Data {
        let html = try BookmarkHTML.export(state)
        guard html.count <= maximum else { throw PBError.invalid("收藏夹 HTML 超过导出上限。") }
        let archive = try ZIPFoundation.Archive(accessMode:.create)
        // 相同内容生成相同字节，后台轮询不会反复覆盖文件或制造历史副本。
        try archive.addEntry(with:"Bookmarks.html",type:.file,uncompressedSize:Int64(html.count),
                             modificationDate:Date(timeIntervalSince1970: 946_684_800),compressionMethod:.deflate) { position,size in
            html.subdata(in:Int(position)..<(Int(position)+size))
        }
        guard let data=archive.data else { throw PBError.damaged }
        return data
    }
}
