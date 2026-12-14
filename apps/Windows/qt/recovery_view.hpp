#pragma once
// 恢复密钥窗口独立于主窗。敏感字段在受保护的窗口内显示，仅显式复制或导出可交付给其他程序。
#include <QQuickView>
#include "recovery_key_actions.hpp"

class RecoveryView final : public QQuickView {
    Q_OBJECT
    Q_PROPERTY(QString secret READ secret CONSTANT)
  public:
    RecoveryView(QWindow *owner, pb::ui::RecoveryKeySource source, const std::wstring &key);
    QString secret() const;
    // 锁定会话时立即清除画面并使尚未完成的系统保存选择失效。
    void revoke();
    void present();
    // 仅将原始密钥写入私有剪贴板，图标反馈由界面按返回值决定。
    Q_INVOKABLE bool copyKey();
    // 取消时保留窗口，失败时返回行内提示。成功写盘并确认后关闭此窗口。
    Q_INVOKABLE QString saveKey();

  private:
    pb::ui::RecoveryKeySource source_;
    const std::wstring &key_;
    bool revoked_{};
};
