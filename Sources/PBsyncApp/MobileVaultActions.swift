// iOS 欢迎和解锁操作按当前窗口布局，适配 iPhone 横屏、iPad 分屏和动态字体。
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
            action("连接服务器", detail: "打开服务器上的保险库", image: "VaultCloud", perform: connect)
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

/// 解锁与下方两个操作共用按钮外形，验证进度只替换主按钮的标题。
struct MobileUnlockActions: View {
    let accent: Color
    let activity: String?
    let unlock, create, connect: () -> Void

    var body: some View {
        VStack(spacing: 12) {
            Button(action: unlock) {
                // 保留大字号下的原按钮高度，读屏只报告一次当前操作。
                Text("解锁").opacity(activity == nil ? 1 : 0)
                    .overlay {
                        if activity != nil {
                            ProgressView().progressViewStyle(.circular).tint(.white).accessibilityHidden(true)
                        }
                    }
                    .accessibilityLabel(Text(activity ?? "解锁"))
            }
            .buttonStyle(UnlockButtonStyle(foreground: .white, background: Color(red: 0, green: 0.42, blue: 0.35)))

            // 按图标和完整标题的总宽度判断能否平分整行，辅助字号或窄分屏下再改为纵排。
            ViewThatFits(in: .horizontal) {
                HStack(spacing: 12) { items(stacked: false) }
                VStack(spacing: 12) { items(stacked: true) }
            }
            .buttonStyle(UnlockButtonStyle(foreground: accent, background: accent.opacity(0.12)))
        }
    }

    @ViewBuilder private func items(stacked: Bool) -> some View {
        Button(action: create) {
            Label("新建保险库", systemImage: "plus.circle").fixedSize(horizontal: !stacked, vertical: true)
        }
        Button(action: connect) {
            Label("连接服务器", systemImage: "cloud").fixedSize(horizontal: !stacked, vertical: true)
        }
    }

    private struct UnlockButtonStyle: ButtonStyle {
        let foreground, background: Color

        func makeBody(configuration: Configuration) -> some View {
            configuration.label
                .font(.subheadline.weight(.semibold))
                .padding(.horizontal, 12)
                .frame(maxWidth: .infinity, minHeight: 52)
                .foregroundStyle(foreground)
                .background(background, in: RoundedRectangle(cornerRadius: 12))
                .contentShape(Rectangle())
                .opacity(configuration.isPressed ? 0.76 : 1)
        }
    }
}
#endif
