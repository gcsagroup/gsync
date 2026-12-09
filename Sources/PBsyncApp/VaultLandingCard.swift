// macOS 和 iOS 使用同一未解锁面板。短窗口、软件键盘和大字号下可滚动，操作保持原生键盘与辅助功能语义。
import SwiftUI
import UniformTypeIdentifiers

struct VaultLandingCard<Content:View>: View {
    let title:String
    let activity:String?
    let content:Content
    @Environment(\.colorScheme) private var scheme

    init(title:String,activity:String?=nil,@ViewBuilder content:()->Content) {
        self.activity=activity
        self.title=title
        self.content=content()
    }

    var body:some View {
        GeometryReader { area in
            ScrollView {
                VStack(spacing:0) {
                    VStack(alignment:.leading,spacing:16) {
                        HStack(spacing:10) {
                            Image(systemName:"lock.fill").foregroundStyle(.white)
                                .frame(width:32,height:32).background(pbsyncAccent,in:RoundedRectangle(cornerRadius:9))
                                .accessibilityHidden(true)
                            Text("PBsync").font(.subheadline.weight(.semibold)).foregroundStyle(.white.opacity(0.9))
                        }
                        Text(title).font(.title2.weight(.semibold)).foregroundStyle(.white)
                            .accessibilityAddTraits(.isHeader)
                    }
                    .padding(.horizontal,26).padding(.vertical,22).frame(maxWidth:.infinity,alignment:.leading)
                    .background {
                        Canvas { context,size in
                            for radius in [CGFloat(84),116,148] {
                                let rect=CGRect(x:size.width-8-radius,y:size.height+38-radius,width:radius*2,height:radius*2)
                                context.stroke(Path(ellipseIn:rect),with:.color(Color(red:0.19,green:0.39,blue:0.34)),lineWidth:1)
                            }
                        }.background(Color(red:0.08,green:0.26,blue:0.23)).accessibilityHidden(true)
                    }.clipped()
                    // 提交后保留表单的布局高度，隐藏输入和辅助功能节点，进度层在原位置接替。
                    VStack(alignment:.leading,spacing:12) { content }
                        .padding(24).frame(maxWidth:.infinity)
                        .opacity(activity == nil ? 1:0)
                        .allowsHitTesting(activity == nil)
                        .accessibilityHidden(activity != nil)
                        .overlay {
                            if let activity {
                                VStack(spacing:12) {
                                    ProgressView().controlSize(.regular).tint(pbsyncAccent)
                                        .frame(width:52,height:52)
                                        .background(pbsyncAccent.opacity(0.10),in:Circle())
                                        .accessibilityHidden(true)
                                    Text(activity).font(.headline)
                                }
                                .accessibilityElement(children:.combine)
                            }
                        }
                }
                .frame(maxWidth:464)
                .background(scheme == .dark ? Color(white:0.13):.white)
                .clipShape(RoundedRectangle(cornerRadius:17))
                .shadow(color:.black.opacity(0.09),radius:9,y:3)
                .padding(16)
                .frame(maxWidth:.infinity,minHeight:area.size.height)
            }
        }
        .background {
            LinearGradient(colors:scheme == .dark ? [Color(white:0.08),Color(red:0.07,green:0.14,blue:0.12)] :
                [Color(red:0.96,green:0.97,blue:0.94),Color(red:0.84,green:0.91,blue:0.87)],
                startPoint:.topLeading,endPoint:.bottomTrailing).ignoresSafeArea()
        }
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
                      defaultFilename:"PBsync 恢复密钥.txt") { result in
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
