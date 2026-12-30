// 使用合成 ZIP 验证 Safari 预览，不读取浏览器历史或用户书签。
import Foundation
import XCTest
import ZIPFoundation
import PBsyncCore

final class SafariImportTests: XCTestCase {
    private let header = "\u{feff} \n<!DOCTYPE NETSCAPE-Bookmark-file-1>"
    private let body = "<DL><A HREF=\"https://example.invalid/\">收藏</A></DL>"

    // 使用无压缩条目，便于只损坏正文并保留可读的目录和原始校验值。
    private func package(_ pages: [String]) throws -> Data {
        let archive = try ZIPFoundation.Archive(accessMode: .create)
        for (index, page) in pages.enumerated() {
            let data = Data(page.utf8)
            try archive.addEntry(with: "导出/页面\(index).HTML", type: .file,
                                 uncompressedSize: Int64(data.count), compressionMethod: .none) { position, size in
                let start = Int(position)
                return data.subdata(in: start..<(start + size))
            }
        }
        return try XCTUnwrap(archive.data)
    }

    // 识别带 BOM 的短页与跨解压块的正文，不能将历史页作为第二份书签。
    func testLocalizedPagesAndLongBody() throws {
        for gap in ["", String(repeating: " ", count: 128 * 1024)] {
            let data = try package(["<html>历史</html>", header + gap + body])
            XCTAssertEqual(try SafariBookmarks.preview(data).items.map(\.title), ["收藏"])
        }
        let duplicate = try package([header + body, header + body])
        XCTAssertThrowsError(try SafariBookmarks.preview(duplicate))
    }

    // 已找到书签也不能跳过后续非书签页的完整性检查。
    func testDamagedHistoryPage() throws {
        let history = "<html>history-page</html>"
        var data = try package([header + body, history])
        let offset = try XCTUnwrap(data.range(of: Data(history.utf8))).lowerBound
        data[offset] ^= 1
        XCTAssertThrowsError(try SafariBookmarks.preview(data))
    }
}
