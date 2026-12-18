#pragma once
// 在隔离桌面触发真实 Qt 托盘信号并点击菜单，不向日常桌面的通知区域注册图标。
#include "client_tray.hpp"
#include "service_tray.hpp"
#include "qt_ui_checks.hpp"

namespace qtCheck {
// 按用户看到的文字和可见性定位，防止把隐藏的启动项当成正在显示的停止项。
inline QAction *trayAction(TrayMenu &menu, const QString &text) {
    for (auto *action : menu.actions())
        if (action->isVisible() && action->text() == text) return action;
    throw std::runtime_error("tray action missing: " + text.toStdString());
}

// 右键只显示菜单。命中区必须与绘制区域重合，禁用项不能意外触发其他操作。
inline void clickTray(QSystemTrayIcon &tray, TrayMenu &menu, const QString &text, const QString &previews,
                      const QString &name) {
    tray.activated(QSystemTrayIcon::Context);
    waitFor([&] { return menu.isVisible() && menu.windowHandle()->isExposed(); }, "tray menu not shown");
    auto *action = trayAction(menu, text);
    const auto row = menu.actionGeometry(action);
    require(action->isEnabled() && row.height() >= 32 && menu.rect().contains(row) &&
            menu.actionAt(row.center()) == action, "tray command clipped or disabled");
    menu.setActiveAction(action);
    if (!previews.isEmpty())
        require(menu.grab().save(previews + "/" + name + ".png"), "tray screenshot failed");
    QTest::mouseClick(&menu, Qt::LeftButton, {}, row.center());
    waitFor([&] { return !menu.isVisible(); }, "tray command did not close menu");
}

// 仅针对已解锁的合成库。锁定后应立即禁止重复锁定，右键与锁定均不触发恢复窗口。
inline void checkClientTray(Session &vault, QQuickWindow *window, const QString &previews) {
    QSystemTrayIcon tray;
    int activated = 0;
    ClientTrayMenu menu(tray, vault, *window, [&] { ++activated; });
    require(vault.opened() && tray.toolTip().contains("已解锁"), "tray status missing after unlock");
    clickTray(tray, menu, "锁定保险库", previews, "client-tray");
    require(!activated && !vault.opened() && !trayAction(menu, "锁定保险库")->isEnabled()
            && !tray.toolTip().contains("已解锁"), "tray lock failed or opened the window");
    clickTray(tray, menu, "打开主窗口", previews, "client-tray-locked");
    require(activated == 1, "tray open did not restore exactly once");
}
} // namespace qtCheck
