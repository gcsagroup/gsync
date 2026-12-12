// macOS 和 iOS 使用同一未解锁面板。短窗口、软件键盘和大字号下可滚动，操作保持原生键盘与辅助功能语义。
import SwiftUI
import UniformTypeIdentifiers

struct VaultLandingCard<Content:View,Footer:View>: View {
    let title:String
    let activity:String?
    let centeredBrand:Bool
    let content:Content
    let footer:Footer
    @Environment(\.colorScheme) private var scheme

    init(title:String,activity:String?=nil,centeredBrand:Bool=false,@ViewBuilder content:()->Content,@ViewBuilder footer:()->Footer) {
        self.title=title; self.activity=activity; self.centeredBrand=centeredBrand; self.content=content(); self.footer=footer()
    }

    var body:some View {
        GeometryReader { area in
            ScrollView {
                VStack(spacing:6) {
                    VStack(alignment:.leading,spacing:18) {
                        let header = centeredBrand ? AnyLayout(VStackLayout(spacing:8)) : AnyLayout(HStackLayout(spacing:12))
                        let size:CGFloat = centeredBrand ? 48:36
                        header {
                            if centeredBrand {
                                GsyncMark(size: size)
                            } else {
                                Image(systemName:"lock.fill").foregroundStyle(.white).font(.body)
                                    .frame(width:size,height:size).background(pbsyncAccent,in:RoundedRectangle(cornerRadius:12))
                                    .accessibilityHidden(true)
                            }
                            Text(title).font(centeredBrand ? .title3.bold() : .headline).accessibilityAddTraits(.isHeader)
                        }
                        .frame(maxWidth:.infinity,alignment:centeredBrand ? .center : .leading)
                        // 进度占用原表单的尺寸；输入和页脚同时退出焦点及读屏导航。
                        VStack(alignment:.leading,spacing:12) { content }
                            .frame(maxWidth:.infinity,alignment:.leading)
                            .opacity(activity == nil ? 1:0)
                            .allowsHitTesting(activity == nil)
                            .accessibilityHidden(activity != nil)
                            .overlay {
                                if let activity {
                                    HStack(spacing:10) {
                                        ProgressView().controlSize(.small).tint(pbsyncAccent).accessibilityHidden(true)
                                        Text(activity).font(.callout)
                                    }
                                }
                            }
                    }
                    .padding(22).frame(maxWidth:.infinity,alignment:.leading)
                    .background(scheme == .dark ? Color(white:0.13) : .white,in:RoundedRectangle(cornerRadius:16))
                    .overlay(RoundedRectangle(cornerRadius:16).strokeBorder(.secondary.opacity(0.16)))
                    .shadow(color:.black.opacity(0.05),radius:6,y:2)
                    footer.opacity(activity == nil ? 1:0).allowsHitTesting(activity == nil).accessibilityHidden(activity != nil)
                }
                .frame(maxWidth:464).padding(16)
                .frame(maxWidth:.infinity,minHeight:area.size.height)
            }
        }.background((scheme == .dark ? Color(white:0.08) : Color(red:0.957,green:0.969,blue:0.965)).ignoresSafeArea())
    }
}

extension VaultLandingCard where Footer == EmptyView {
    init(title:String,@ViewBuilder content:()->Content) {
        self.init(title:title,content:content,footer:{ EmptyView() })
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

// 卡外入口使用文字链接外观，保留足够的点击和键盘焦点区域。
struct VaultLandingLink:ButtonStyle {
    func makeBody(configuration:Configuration)->some View {
        configuration.label.font(.subheadline).foregroundStyle(pbsyncAccent)
            .padding(.horizontal,4).frame(minHeight:44).contentShape(Rectangle())
            .opacity(configuration.isPressed ? 0.65:1)
    }
}

// 两种状态各有一个主操作。次级按钮保留完整标题，空间不足时由外层改为纵排。
struct VaultLandingButton:ButtonStyle {
    var primary=false
    @Environment(\.isEnabled) private var enabled
    func makeBody(configuration:Configuration)->some View {
        configuration.label.fixedSize(horizontal:true,vertical:false)
            .font(primary ? .subheadline.weight(.semibold):.subheadline).padding(.horizontal,8)
            .frame(maxWidth:.infinity,minHeight:primary ? 48:44)
            .foregroundStyle(primary ? Color.white:Color.primary)
            .background(primary ? Color(red:0,green:0.42,blue:0.35):Color.clear,in:RoundedRectangle(cornerRadius:8))
            .overlay(RoundedRectangle(cornerRadius:8).stroke(primary ? Color.clear:Color.secondary.opacity(0.3)))
            .contentShape(RoundedRectangle(cornerRadius:8))
            .opacity(!enabled ? 0.5:configuration.isPressed ? 0.76:1)
    }
}

/// 两个 Apple 客户端共用的恢复密钥面板。在用户点击导出时才把文本交给系统选择器。
struct RecoveryKeyCard: View {
    let key: String
    let copy: () -> Bool
    let finish: () -> Void
    @State private var exporting = false
    @State private var document: ExportDocument?
    @State private var feedback = ""

    var body: some View {
        VaultLandingCard(title:"保存恢复密钥") {
            Text("此密钥可解锁保险库。导出的 TXT 文件为明文，请妥善保管。").font(.callout)
            Text(key).font(.system(.body,design:.monospaced)).textSelection(.enabled).privacySensitive()
                .fixedSize(horizontal:false,vertical:true).padding(12)
                .frame(maxWidth:.infinity,alignment:.leading).background(.quaternary,in:RoundedRectangle(cornerRadius:8))
            ViewThatFits(in:.horizontal) {
                HStack(spacing:8) { actions }
                VStack(spacing:8) { actions }
            }
            if !feedback.isEmpty { Text(feedback).font(.callout) }
            Button("我已保存", action:finish).buttonStyle(VaultLandingButton(primary:true))
        }
        .fileExporter(isPresented:$exporting, document:document, contentType:.plainText,
                      defaultFilename:"Gsync 恢复密钥.txt") { result in
            switch result {
            case .success: feedback = "文件已保存"
            case .failure(let error):
                if (error as NSError).code != NSUserCancelledError { feedback = "保存失败，请检查目标位置后重试" }
            }
        }
        .onChange(of:exporting) { _, shown in if !shown { document = nil } }
    }

    @ViewBuilder private var actions: some View {
        Button("复制") { feedback = copy() ? "已复制" : "复制失败，请重试" }.buttonStyle(VaultLandingButton())
        Button("保存到文件") {
            feedback = ""
            // 四端均导出无 BOM、无换行的 UTF-8 密钥原文。
            document = ExportDocument(data: Data(key.utf8))
            exporting = true
        }.buttonStyle(VaultLandingButton())
    }
}
