// iOS 欢迎页按当前窗口而非设备型号布局，适配 iPhone 横屏、iPad 分屏和动态字体。
#if os(iOS)
import SwiftUI

struct MobileVaultActions: View {
    let window: MobileVaultLayout
    let open: () -> Void
    let create: () -> Void
    let connect: () -> Void
    @ScaledMetric(relativeTo: .subheadline) private var rowMinimum = MobileVaultLayout.minimumRowWidth
    @Environment(\.dynamicTypeSize) private var typeSize

    private var wide: Bool {
        window.usesColumns(scaledMinimum: rowMinimum, accessibility: typeSize.isAccessibilitySize)
    }

    var body: some View {
        let layout = wide ? AnyLayout(HStackLayout(spacing: 14)) : AnyLayout(VStackLayout(spacing: 0))
        layout {
            action("打开保险库", detail: "选择本地保险库", image: "VaultOpen", perform: open)
            if !wide { Divider() }
            action("新建保险库", detail: "创建本地加密文件", image: "VaultCreate", perform: create)
            if !wide { Divider() }
            action("连接服务器", detail: "访问远端保险库", image: "VaultCloud", perform: connect)
        }
        .frame(maxWidth: wide ? MobileVaultLayout.maximumWidth : 460)
    }

    private func action(_ title: String, detail: String, image: String, perform: @escaping () -> Void) -> some View {
        let narrow = window.width < 370
        let stacked = wide || typeSize.isAccessibilitySize
        let size: CGFloat = narrow ? 38 : 46
        let layout = stacked ? AnyLayout(VStackLayout(spacing: 14)) : AnyLayout(HStackLayout(spacing: narrow ? 10 : 16))
        return Button(action: perform) {
            layout {
                Image(image).resizable().scaledToFit().frame(width: size, height: size).accessibilityHidden(true)
                VStack(alignment: stacked ? .center : .leading, spacing: 5) {
                    Text(title).font(.subheadline.weight(.semibold))
                    Text(detail).font(.footnote).foregroundStyle(.secondary)
                }
                .multilineTextAlignment(stacked ? .center : .leading)
                .fixedSize(horizontal: false, vertical: true)
                .frame(maxWidth: .infinity, alignment: stacked ? .center : .leading)
                if !stacked {
                    Image(systemName: "chevron.right").font(.subheadline).foregroundStyle(.secondary).accessibilityHidden(true)
                }
            }
            .padding(.horizontal, wide ? 12 : 4)
            .padding(.vertical, 12)
            .frame(maxWidth: .infinity, minHeight: wide ? 136 : (narrow ? 76 : 82))
            .contentShape(Rectangle())
        }
        .buttonStyle(.plain)
        .accessibilityLabel(title)
        .accessibilityHint(detail)
    }
}

/// 解锁页只显示三个辅助操作。优先等宽排列，动态字体放不下完整标签时才改为纵排。
struct MobileUnlockActions: View {
    let create, connect, generate: () -> Void

    var body: some View {
        ViewThatFits(in: .horizontal) {
            HStack(spacing: 0) { items(stacked: false) }
            VStack(spacing: 0) { items(stacked: true) }
        }
        .buttonStyle(.plain)
    }

    @ViewBuilder private func items(stacked: Bool) -> some View {
        shortcut("新建保险库", icon: "plus.circle", stacked: stacked, action: create)
        shortcut("连接服务器", icon: "cloud", stacked: stacked, action: connect)
        shortcut("密码生成器", icon: "die.face.5", stacked: stacked, action: generate)
    }

    private func shortcut(_ title: String, icon: String, stacked: Bool, action: @escaping () -> Void) -> some View {
        let layout = stacked ? AnyLayout(HStackLayout(spacing: 12)) : AnyLayout(VStackLayout(spacing: 6))
        return Button(action: action) {
            layout {
                Image(systemName: icon).font(.title3).foregroundStyle(.tint).frame(width: 24).accessibilityHidden(true)
                Text(title).font(.footnote).foregroundStyle(.secondary).fixedSize(horizontal: !stacked, vertical: true)
            }
            .padding(.horizontal, 4)
            .frame(maxWidth: .infinity, minHeight: stacked ? 48 : 64, alignment: stacked ? .leading : .center)
            .contentShape(Rectangle())
        }
    }
}
#endif
