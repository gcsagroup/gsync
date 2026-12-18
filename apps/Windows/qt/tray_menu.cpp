// Windows 托盘弹层。沿用 QMenu 的操作几何和导航，按系统主题绘制状态、图标、选中和停用态。
#include "tray_menu.hpp"
#include <QFontDatabase>
#include <QGuiApplication>
#include <QPainter>
#include <QStyleHints>
#include <QSystemTrayIcon>
#include <windows.h>

TrayMenu::TrayMenu(const QString &title, QSystemTrayIcon &tray, const std::function<void()> &activate)
    : header_(addAction(title)), brand_(QStringLiteral(":/Gsync.ico")),
      symbols_(QFontDatabase::hasFamily(QStringLiteral("Segoe Fluent Icons"))
                   ? QStringLiteral("Segoe Fluent Icons") : QStringLiteral("Segoe MDL2 Assets")) {
    header_->setEnabled(false);
    setAttribute(Qt::WA_TranslucentBackground);
    QFont body(QStringLiteral("Microsoft YaHei UI"));
    body.setPixelSize(14);
    setFont(body);
    symbols_.setPixelSize(16);
    setMinimumWidth(236);
    // 让 Qt 的命中范围与绘制区域一致，分隔线两边留出点击间隙。
    setStyleSheet(QStringLiteral("QMenu { padding: 5px; } QMenu::item { height: 36px; padding: 0 14px 0 42px; }"
                                 "QMenu::separator { height: 9px; }"));
    addSeparator();
    command(tr("打开主窗口"), Glyph::Open, activate);
    // 直接显示自绘菜单。右键和键盘的上下文请求不唤起主窗，失去焦点后由 QMenu 收起。
    connect(&tray, &QSystemTrayIcon::activated, this, [this, activate](QSystemTrayIcon::ActivationReason reason) {
        if (reason == QSystemTrayIcon::Trigger || reason == QSystemTrayIcon::DoubleClick) {
            activate();
        } else if (reason == QSystemTrayIcon::Context) {
            popup(QCursor::pos());
            SetForegroundWindow(reinterpret_cast<HWND>(winId()));
        }
    });
}

QAction *TrayMenu::command(const QString &text, Glyph glyph, std::function<void()> invoke) {
    auto *action = addAction(text);
    action->setData(static_cast<int>(glyph));
    connect(action, &QAction::triggered, this, std::move(invoke));
    return action;
}

void TrayMenu::setStatus(const QString &text, Tone tone) {
    if (text == status_ && tone == tone_) return;
    status_ = text;
    tone_ = tone;
    setAccessibleName(header_->text() + QStringLiteral("，") + text);
    update();
}

void TrayMenu::paintEvent(QPaintEvent *) {
    const bool dark = QGuiApplication::styleHints()->colorScheme() == Qt::ColorScheme::Dark;
    const QColor ink(dark ? "#f4f5f5" : "#182426");
    const QColor muted(dark ? "#bac2c1" : "#606d6c");
    const QColor accent(dark ? "#86dac7" : "#007665");
    const QColor warning(dark ? "#ffc46a" : "#a35b00");
    const QColor danger(dark ? "#ffaaa1" : "#ad342a");
    const QColor line(dark ? "#484b4b" : "#e2e7e6");
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(dark ? QColor("#595d5c") : QColor("#cdd6d4"));
    p.setBrush(dark ? QColor("#272a2a") : QColor("#ffffff"));
    p.drawRoundedRect(QRectF(rect()).adjusted(.5, .5, -.5, -.5), 10, 10);
    for (auto *action : actions()) {
        if (!action->isVisible()) continue;
        const auto row = actionGeometry(action);
        const auto y = row.center().y();
        if (action->isSeparator()) {
            p.fillRect(row.left() + 9, y, row.width() - 18, 1, line);
            continue;
        }
        if (action == header_) {
            brand_.paint(&p, QRect(row.left() + 8, y - 12, 24, 24));
            auto title = font();
            title.setWeight(QFont::DemiBold);
            p.setFont(title);
            p.setPen(ink);
            p.drawText(row.adjusted(40, 0, -6, 0), Qt::AlignVCenter, action->text());
            auto small = font();
            small.setPixelSize(12);
            p.setFont(small);
            const auto color = tone_ == Tone::Active ? accent : tone_ == Tone::Pending ? warning : muted;
            p.setPen(color);
            p.drawText(row.adjusted(0, 0, -12, 0), Qt::AlignVCenter | Qt::AlignRight, status_);
            p.setBrush(color);
            p.setPen(Qt::NoPen);
            p.drawEllipse(QPointF(row.right() - 21 - p.fontMetrics().horizontalAdvance(status_), y + 1), 3.5, 3.5);
            continue;
        }
        const auto glyph = static_cast<Glyph>(action->data().toInt());
        const bool selected = action == activeAction() && action->isEnabled();
        const bool destructive = glyph == Glyph::Exit || glyph == Glyph::Stop;
        const auto highlight = destructive ? danger : accent;
        if (selected) {
            p.setPen(Qt::NoPen);
            auto tint = highlight;
            tint.setAlphaF(dark ? .15 : .09);
            p.setBrush(tint);
            p.drawRoundedRect(row.adjusted(1, 1, -1, -1), 6, 6);
        }
        auto color = selected ? highlight : ink;
        if (!action->isEnabled()) color.setAlphaF(.40);
        p.setPen(color);
        p.setFont(symbols_);
        p.drawText(QRect(row.left() + 8, row.top(), 24, row.height()), Qt::AlignCenter,
                   QString(QChar(static_cast<char16_t>(glyph))));
        p.setFont(font());
        p.drawText(row.adjusted(40, 0, -8, 0), Qt::AlignVCenter, action->text());
    }
}
