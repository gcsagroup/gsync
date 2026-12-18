#pragma once
// 客户端托盘操作沿用当前会话和主窗，不读取条目，也不在状态文字中透露库名和路径。
#include "session.hpp"
#include "tray_menu.hpp"
#include <QApplication>
#include <QSystemTrayIcon>
#include <QWindow>

class ClientTrayMenu final : public TrayMenu {
  public:
    // 系统设置始终可访问。锁定操作只在库已打开时有效，与标题栏锁定行为一致。
    ClientTrayMenu(QSystemTrayIcon &tray, Session &session, QWindow &window, const std::function<void()> &activate)
        : TrayMenu(QStringLiteral("Gsync"), tray, activate) {
        auto *lock = command(tr("锁定保险库"), Glyph::Lock, [&session] {
            if (session.opened()) session.lock();
        });
        command(tr("系统设置"), Glyph::Settings, [&window, activate] {
            activate();
            QMetaObject::invokeMethod(&window, "openSettings");
        });
        addSeparator();
        command(tr("退出程序"), Glyph::Exit, &QApplication::quit);
        const auto refresh = [this, &session, &tray, lock] {
            const auto status = session.opened() ? tr("已解锁")
                              : session.location().isEmpty() ? tr("未打开") : tr("已锁定");
            lock->setEnabled(session.opened());
            setStatus(status, session.opened() ? Tone::Active : Tone::Neutral);
            const auto label = QStringLiteral("Gsync · ") + status;
            if (tray.toolTip() != label) tray.setToolTip(label);
        };
        connect(&session, &Session::changed, this, refresh);
        refresh();
    }
};
