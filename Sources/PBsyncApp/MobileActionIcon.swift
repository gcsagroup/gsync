// 手机端的功能图标只使用随应用分发的线稿，系统菜单和自定义按钮共用相同的模板图。
#if os(iOS)
import SwiftUI
import UIKit

/// 码位与 scripts/make-mobile-icons.py 及 Android LibraryUi.Icon 对应，选中和危险状态由外层着色。
enum MobileActionIcon: Int, CaseIterable {
    case back = 0xe5cb, forward = 0xe5cc, down = 0xe5cf, up = 0xe5d8, moveDown = 0xe5db
    case close = 0xe5cd, more = 0xe5d4, add = 0xe145, download = 0xe2c4, trash = 0xe872
    case attach = 0xe226, copy = 0xe14d, edit = 0xe3c9, search = 0xe8b6
    case lock = 0xe897, eye = 0xe8f4, eyeOff = 0xe8f5, folder = 0xe2c7, folderAdd = 0xe2cc
    case site = 0xe894, account = 0xe853, file = 0xe873, cloud = 0xe2c2, backup = 0xe2c3
    case reload = 0xe5d5, restore = 0xe8b3, key = 0xe0da, biometric = 0xe90d
    case settings = 0xe8b8, stop = 0xe047, sort = 0xe164, compare = 0xe915, reading = 0xe242
    // 底栏图形与安卓、桌面保持一致。只有当前标签使用实心版本。
    case starTab = 0xf001, starSelected = 0xf002, keyTab = 0xf003, keySelected = 0xf004
    case syncTab = 0xf005, syncSelected = 0xf006, chatTab = 0xf007, chatSelected = 0xf008
    case dice = 0xf009, createVault = 0xf00a

    /// 系统菜单需要 Image 才能显示图标。按屏幕倍率一次绘制，避免文字样式或辅助字号改变笔画。
    @MainActor private static let templates: [MobileActionIcon: UIImage] = {
        let size: CGFloat = 22
        guard let font = UIFont(name: "PBsyncActions", size: size) else {
            assertionFailure("未注册 PBsyncActions.ttf")
            return [:]
        }
        let renderer = UIGraphicsImageRenderer(size: CGSize(width: size, height: size))
        var result: [MobileActionIcon: UIImage] = [:]
        for icon in MobileActionIcon.allCases {
            guard let scalar = Unicode.Scalar(icon.rawValue) else { continue }
            let glyph = String(scalar) as NSString
            result[icon] = renderer.image { _ in
                glyph.draw(at: .zero, withAttributes: [.font: font, .foregroundColor: UIColor.black])
            }.withRenderingMode(.alwaysTemplate)
        }
        return result
    }()

    /// 只替换系统导航栏的返回图形，保留原生的侧滑手势、返回历史和点击热区。
    @MainActor static func installBackIndicator() {
        guard let arrow = templates[.back] else { return }
        let bar = UINavigationBar.appearance()
        bar.backIndicatorImage = arrow
        bar.backIndicatorTransitionMaskImage = arrow
    }

    @MainActor var image: Image {
        guard let template = Self.templates[self] else { return Image(systemName: "questionmark.square") }
        return Image(uiImage: template).renderingMode(.template)
    }

    /// 始终让系统从动作文字生成菜单和读屏名称，不暴露私用区字符。
    @MainActor func label(_ title: String) -> Label<Text, Image> {
        Label { Text(title) } icon: { image }
    }
}
#endif
