#if os(macOS)
import AppKit
import SwiftUI
import XCTest
@testable import PBsyncApp

final class GsyncMarkTests: XCTestCase {
    @MainActor func testSidebarRendersTheTwoBookmarkColors() throws {
        let renderer = ImageRenderer(content: GsyncMark(size: 36))
        let image = try XCTUnwrap(renderer.cgImage)
        let bitmap = NSBitmapImageRep(cgImage: image)
        var hasGreen = false
        var hasIvory = false
        for y in 0..<bitmap.pixelsHigh {
            for x in 0..<bitmap.pixelsWide {
                guard let color = bitmap.colorAt(x: x, y: y)?.usingColorSpace(.sRGB),
                      color.alphaComponent > 0.9 else { continue }
                hasGreen = hasGreen || color.greenComponent - color.redComponent > 0.12
                hasIvory = hasIvory || (color.redComponent > 0.85 && color.greenComponent > 0.8
                                       && color.blueComponent < color.redComponent)
            }
        }
        XCTAssertTrue(hasGreen && hasIvory, "侧栏应实际绘制墨绿底色和象牙白书签")
    }
}
#endif
