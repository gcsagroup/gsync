// macOS 欢迎页和表单共用的卡片、位置和凭据控件。控件只负责显示，选择授权及提交由上层处理。
#if os(macOS)
import SwiftUI
import PBsyncCore

struct DesktopVaultActions: View {
    let width: CGFloat
    let open: (() -> Void)?
    let create: () -> Void
    let connect: () -> Void

    var body: some View {
        let vertical = width < (open == nil ? 380 : 616)
        let gap: CGFloat = open == nil ? 12 : 16
        let layout = vertical ? AnyLayout(VStackLayout(spacing: gap)) : AnyLayout(HStackLayout(spacing: gap))
        layout {
            if let open { card("打开保险库", "选择已有的本地保险库", "VaultOpen", action: open) }
            card("新建保险库", "在本机创建加密文件", "VaultCreate", action: create)
            card("连接服务器", "访问服务器上的保险库", "VaultCloud", action: connect)
        }
    }

    private func card(_ title: String, _ detail: String, _ image: String, action: @escaping () -> Void) -> some View {
        let expanded = open != nil
        let side: CGFloat = expanded ? 48 : 30
        return Button(action: action) {
            VStack(alignment: .leading, spacing: 0) {
                HStack(spacing: 12) {
                    Image(image).resizable().scaledToFit().frame(width: side, height: side).accessibilityHidden(true)
                    if !expanded { Text(title).font(.system(size: 15, weight: .semibold)) }
                    Spacer(minLength: 0)
                    Image(systemName: expanded ? "arrow.right" : "chevron.right")
                        .font(.system(size: expanded ? 17 : 12, weight: .medium)).foregroundStyle(.secondary)
                }
                if expanded {
                    Spacer(minLength: 14)
                    Text(title).font(.system(size: 18, weight: .semibold)).padding(.bottom, 5)
                    Text(detail).font(.system(size: 14)).foregroundStyle(.secondary)
                }
            }
            .padding(.horizontal, expanded ? 22 : 16)
            .padding(.top, expanded ? 18 : 0).padding(.bottom, expanded ? 21 : 0)
            .frame(maxWidth: .infinity, minHeight: expanded ? 160 : 62, alignment: .leading)
            .contentShape(Rectangle())
        }
        .buttonStyle(DesktopVaultCardStyle(radius: expanded ? 14 : 10))
        .accessibilityLabel(title).accessibilityHint(expanded ? detail : "")
    }
}

private struct DesktopVaultCardStyle: ButtonStyle {
    let radius: CGFloat

    func makeBody(configuration: Configuration) -> some View {
        configuration.label.modifier(DesktopVaultCard(radius: radius, pressed: configuration.isPressed))
    }
}

struct DesktopVaultCard: ViewModifier {
    var radius: CGFloat = 14
    var pressed: Bool? = nil
    @State private var hovered = false

    func body(content: Content) -> some View {
        let shape = RoundedRectangle(cornerRadius: radius)
        content
            .background(pbsyncAccent.opacity(pressed == true ? 0.1 : hovered ? 0.04 : 0))
            .background(Color(nsColor: .controlBackgroundColor), in: shape)
            .clipShape(shape)
            .overlay(shape.strokeBorder(hovered ? pbsyncAccent.opacity(0.5) : Color.primary.opacity(0.1))
                .allowsHitTesting(false))
            .shadow(color: .black.opacity(0.045), radius: 2, y: 2)
            .onHover { if pressed != nil { hovered = $0 } }
    }
}

/// 与 Windows 一样允许选取路径文本。仅显示用户已选位置，操作失败时绝不以异常文本替代地址。
struct DesktopVaultLocationRow: View {
    let location: VaultLocation?
    let creating: Bool
    let choose: () -> Void
    var authorize: (() -> Void)? = nil

    var body: some View {
        let remote = location?.remote == true
        let title = remote ? "远程保险库" : location.map { ($0.display as NSString).lastPathComponent } ?? "保存位置"
        HStack(spacing: 12) {
            Image(remote ? "VaultCloud" : "VaultOpen").resizable().scaledToFit()
                .frame(width: 36, height: 36).accessibilityHidden(true)
            VStack(alignment: .leading, spacing: 3) {
                Text(verbatim: title).font(.system(size: 16, weight: .semibold)).lineLimit(1)
                Text(verbatim: location?.display ?? "设置文件名和保存目录")
                    .font(.system(size: 13)).foregroundStyle(.secondary)
                    .lineLimit(1).truncationMode(.middle).textSelection(.enabled)
            }
            .frame(maxWidth: .infinity, alignment: .leading)
            if let authorize, !remote, location?.child == nil {
                Menu {
                    Button("授权保险库所在目录", action: authorize)
                } label: { Image(systemName: "ellipsis.circle") }
                .menuStyle(.borderlessButton).fixedSize().accessibilityLabel("位置选项")
            }
            if !remote || !creating {
                Button(action: choose) {
                    HStack(spacing: 6) {
                        Text(remote ? "打开本地库" : location == nil ? "选择" : "更换")
                        Image(systemName: "chevron.right").font(.caption)
                    }
                    .frame(minHeight: 36).contentShape(Rectangle())
                }
                .buttonStyle(.plain).foregroundStyle(pbsyncAccent).fixedSize()
            }
        }
        .padding(.horizontal, 14).padding(.vertical, 11)
        .background(pbsyncAccent.opacity(0.07), in: RoundedRectangle(cornerRadius: 10))
    }
}

/// 每次换页销毁字段，失焦或离开活动窗口时遮盖明文。显隐切换不改变提交目标。
struct DesktopVaultSecret: View {
    let placeholder: String
    @Binding var value: String
    var autofocus = false
    var focusRequest: UUID? = nil
    let submit: () -> Void
    @Environment(\.scenePhase) private var phase
    @Environment(\.isEnabled) private var enabled
    @State private var revealed = false
    private enum Field { case masked, visible }
    @FocusState private var focus: Field?

    var body: some View {
        HStack(spacing: 4) {
            Group {
                if revealed { TextField(placeholder, text: $value) }
                else { SecureField(placeholder, text: $value) }
            }
            .textFieldStyle(.plain).font(.system(size: 14)).autocorrectionDisabled()
            .privacySensitive().textContentType(.password)
            .focused($focus, equals: revealed ? .visible : .masked).onSubmit(submit)
            Button {
                revealed.toggle()
                focus = revealed ? .visible : .masked
            } label: {
                Image(systemName: revealed ? "eye.slash" : "eye").frame(width: 36, height: 36)
            }
            .buttonStyle(.plain).accessibilityLabel(revealed ? "隐藏密码" : "显示密码")
        }
        .padding(.leading, 12).frame(minHeight: 40)
        .overlay(RoundedRectangle(cornerRadius: 8).strokeBorder(focus == nil ? Color.secondary.opacity(0.4) : pbsyncAccent)
            .allowsHitTesting(false))
        .onAppear { if autofocus && enabled { focus = .masked } }
        .onChange(of: focusRequest) { _, _ in focus = revealed ? .visible : .masked }
        .onChange(of: enabled) { _, active in
            if !active { revealed = false }
            else if autofocus { focus = .masked }
        }
        .onChange(of: phase) { _, state in if state != .active { revealed = false } }
        .onChange(of: focus) { _, next in if next == nil { revealed = false } }
    }
}

/// 窄屏或动态字体放大时换为上下排。布局只移动同一个凭据框，保留输入和焦点。
struct VaultUnlockRow:Layout {
    let minimumField:CGFloat
    private let gap:CGFloat=8

    func sizeThatFits(proposal:ProposedViewSize,subviews:Subviews,cache:inout ())->CGSize {
        let action=subviews[1].sizeThatFits(.unspecified)
        let width=proposal.width ?? minimumField+gap+action.width
        let stacked=width<minimumField+gap+action.width
        let field=subviews[0].sizeThatFits(.init(width:stacked ? width : width-gap-action.width,height:nil))
        return CGSize(width:width,height:stacked ? field.height+gap+action.height : max(field.height,action.height))
    }

    func placeSubviews(in bounds:CGRect,proposal:ProposedViewSize,subviews:Subviews,cache:inout ()) {
        let action=subviews[1].sizeThatFits(.unspecified)
        let stacked=bounds.width<minimumField+gap+action.width
        let width=stacked ? bounds.width : bounds.width-gap-action.width
        subviews[0].place(at:bounds.origin,anchor:.topLeading,proposal:.init(width:width,height:nil))
        let point=stacked ? CGPoint(x:bounds.minX,y:bounds.maxY-action.height) :
            CGPoint(x:bounds.maxX-action.width,y:bounds.minY)
        subviews[1].place(at:point,anchor:.topLeading,proposal:.init(width:stacked ? bounds.width : action.width,height:nil))
    }
}

/// 提交期间仅替换主按钮文字，按钮宽度及表单高度保持不变。
struct DesktopVaultSubmit: View {
    let title: String
    let busy: Bool
    let action: () -> Void

    var body: some View {
        Button(action: action) {
            Text(title).font(.system(size: 14, weight: .semibold)).opacity(busy ? 0 : 1)
                .frame(minWidth: title == "解锁" ? 96 : 112, minHeight: 40)
                .background(Color(red: 0, green: 0.42, blue: 0.35), in: RoundedRectangle(cornerRadius: 8))
                .foregroundStyle(.white)
                .overlay { if busy { ProgressView().controlSize(.small).tint(.white) } }
        }
        .buttonStyle(.plain).accessibilityLabel(title)
    }
}
#endif
