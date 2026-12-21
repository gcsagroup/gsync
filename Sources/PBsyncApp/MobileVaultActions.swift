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
        let layout = wide ? AnyLayout(HStackLayout(spacing: 14)) : AnyLayout(VStackLayout(spacing: 12))
        layout {
            action("打开保险库", detail: "选择本地保险库", image: "VaultOpen", perform: open)
            action("新建保险库", detail: "创建本地加密文件", image: "VaultCreate", perform: create)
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
            .padding(.horizontal, wide || narrow ? 14 : 20)
            .padding(.vertical, 14)
            .frame(maxWidth: .infinity, minHeight: stacked ? 156 : (narrow ? 84 : 96))
            .background(Color(uiColor: .secondarySystemGroupedBackground), in: RoundedRectangle(cornerRadius: 20))
            .overlay(RoundedRectangle(cornerRadius: 20).strokeBorder(.secondary.opacity(0.16)))
            .contentShape(RoundedRectangle(cornerRadius: 20))
        }
        .buttonStyle(.plain)
        .accessibilityLabel(title)
        .accessibilityHint(detail)
    }
}
#endif
