// iOS 附件选择期间只记录操作身份与有效期，不保存文件、口令或可用于解锁的凭据。
import Foundation

/// 系统选择器与发起它的解锁会话一一对应。独立于 SwiftUI，便于验证取消、迟到回调与超时。
struct MobileAttachmentPicker {
    enum Outcome: Equatable { case accepted, stale, locked }

    private struct Request {
        let id = UUID()
        let epoch: UUID
        let deadline: ContinuousClock.Instant
    }
    private var request: Request?
    var id: UUID? { request?.id }
    var deadline: ContinuousClock.Instant? { request?.deadline }

    /// 拒绝重入，第二次点击不能替换仍在等待系统返回的操作或延长其有效期。
    mutating func begin(epoch: UUID, now: ContinuousClock.Instant = .now) -> UUID? {
        guard request == nil else { return nil }
        request = Request(epoch: epoch, deadline: now.advanced(by: .seconds(300)))
        return id
    }

    /// 单调时钟包含休眠时间。应用挂起期间定时任务可能未运行，回到前台和接受结果前均须再次校验。
    func allowsReturn(epoch: UUID, protectedDataAvailable: Bool, now: ContinuousClock.Instant = .now) -> Bool {
        guard let request else { return false }
        return request.epoch == epoch && protectedDataAvailable && now < request.deadline
    }

    /// 成功、失败、取消均只能消费一次。旧回调既不能操作新会话，也不能取消另一个选择器。
    mutating func finish(_ ticket: UUID, epoch: UUID, protectedDataAvailable: Bool,
                         now: ContinuousClock.Instant = .now) -> Outcome {
        guard id == ticket else { return .stale }
        defer { request = nil }
        return allowsReturn(epoch: epoch, protectedDataAvailable: protectedDataAvailable, now: now) ? .accepted : .locked
    }
}

#if os(iOS)
/// 每个发起按钮只持有自己的请求号。系统会在回调前收起面板，面板的显示状态不承担身份校验。
@MainActor struct MobileAttachmentDialog {
    var isPresented = false
    private var ticket: UUID?

    @discardableResult
    mutating func present(using model: UnifiedVaultModel, epoch: UUID) -> Bool {
        guard let id = model.beginAttachmentPicker(epoch: epoch) else { return false }
        ticket = id
        isPresented = true
        return true
    }

    /// 导入的业务回调仅在原会话有效时运行，取消和导出只需结束本次选择。
    mutating func finish(using model: UnifiedVaultModel, perform: () -> Void = {}) {
        guard let ticket else { return }
        self.ticket = nil
        isPresented = false
        model.finishAttachmentPicker(ticket, perform: perform)
    }
}
#endif
