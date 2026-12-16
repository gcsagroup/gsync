#pragma once
// Windows 界面验收共用的可见控件查找、真实鼠标点击与图标检查。
#include <QQuickItem>
#include <QQuickWindow>
#include <QSignalSpy>
#include <QFont>
#include <QTest>
#include <functional>
#include <stdexcept>

namespace qtCheck {
inline void require(bool ok, const char *message) {
    if (!ok)
        throw std::runtime_error(message);
}
inline void waitFor(const std::function<bool()> &check, const char *message) {
    require(QTest::qWaitFor(check, 15000), message);
}
inline QQuickItem *item(QQuickItem *root, const QString &name) {
    if (root->objectName() == name && root->isVisible())
        return root;
    for (auto *child : root->childItems())
        if (auto result = item(child, name))
            return result;
    return nullptr;
}
inline QQuickItem *visibleItem(QQuickWindow *w, const QString &name) {
    QQuickItem *result{};
    waitFor(
        [&] {
            result = item(w->contentItem(), name);
            return result != nullptr;
        },
        qPrintable(name));
    return result;
}
inline void click(QQuickWindow *w, const QString &name) {
    auto control = visibleItem(w, name);
    // 长路径的文本绘制范围可能比输入框还宽，鼠标要点击屏幕上可见的控件中心。
    const auto center = QPointF(control->width() / 2, control->height() / 2);
    QTest::mouseClick(w, Qt::LeftButton, {}, control->mapToScene(center).toPoint());
}
// 按弹层在窗口中的实际可见范围验收，防止样式定位或滚动容器让列表盖住选择框。
inline QQuickItem *checkChoicePopup(QQuickItem *field, QObject *popup) {
    require(popup, "missing dropdown");
    waitFor([&] { return popup->property("opened").toBool(); }, "dropdown did not open");
    auto *list = popup->property("contentItem").value<QQuickItem *>();
    require(list && list->property("boundsBehavior").isValid() && list->property("boundsBehavior").toInt() == 0,
            "dropdown list allowed overscroll");
    auto rect = [](QQuickItem *part) { return part->mapRectToScene(QRectF(QPointF{}, part->size())); };
    // Fluent 弹窗入场时会缩放控件，但浮层挂在独立的窗口遮罩上。等两者回到同一比例再比较。
    waitFor([&] { return list->height() > 0 && list->width() > 0 && qAbs(rect(field).width() - field->width()) < 0.01; },
            "dropdown layout did not settle");
    const auto box = rect(field);
    const auto panel = rect(list).adjusted(-popup->property("leftPadding").toReal(), -popup->property("topPadding").toReal(),
                                           popup->property("rightPadding").toReal(), popup->property("bottomPadding").toReal());
    require(qAbs(panel.left() - box.left()) <= 1 && qAbs(panel.right() - box.right()) <= 1
            && (panel.top() >= box.bottom() + 4 || panel.bottom() <= box.top() - 4)
            && panel.top() >= 0 && panel.bottom() <= field->window()->height(),
            qPrintable(QString("%1 dropdown bounds %2,%3 %4x%5 versus field %6,%7 %8x%9")
                       .arg(field->objectName()).arg(panel.x()).arg(panel.y()).arg(panel.width()).arg(panel.height())
                       .arg(box.x()).arg(box.y()).arg(box.width()).arg(box.height())));
    return list;
}
// 以窗口内的实际上下边界验证对齐。按钮可能是图标或文字，输入框也可能经 Loader 或另一层布局承载。
inline void checkFormRow(QQuickWindow *window, const QStringList &names) {
    auto *first = visibleItem(window, names.first());
    // Loader 换页时控件已可见，但 Layout 要到下一帧才会分配尺寸。
    QSignalSpy frame(window, &QQuickWindow::frameSwapped);
    window->update();
    waitFor([&] { return !frame.isEmpty(); }, "form row did not render");
    // TextInput 的 boundingRect 是字形范围，外框必须按控件本身分配的尺寸测量。
    const auto expected = first->mapRectToScene(QRectF(QPointF{}, first->size()));
    for (const auto &name : names) {
        auto *control = visibleItem(window, name);
        const auto rect = control->mapRectToScene(QRectF(QPointF{}, control->size()));
        // 弹窗进场时整体会缩放，高度按布局单位验证，上下边界在同一帧的窗口坐标中比较。
        require(control->height() == 42 && qAbs(rect.top() - expected.top()) < 0.01
                && qAbs(rect.bottom() - expected.bottom()) < 0.01,
                qPrintable(QString("%1 form row misaligned: top %2, height %3, expected top %4 and height 42")
                               .arg(name).arg(rect.top()).arg(control->height()).arg(expected.top())));
    }
}
// 检查真正渲染的系统图标与保留的动作名称，避免按钮仍绘制文字或只留下空命中区域。
inline void checkActionIcon(QQuickWindow *window, const QString &name, char16_t code) {
    auto *button = visibleItem(window, name);
    auto *face = button->property("contentItem").value<QQuickItem *>();
    require(face && face->property("text").toString() == QString(QChar(code))
                && face->property("font").value<QFont>().family() == "Segoe MDL2 Assets"
                && !button->property("text").toString().isEmpty()
                && button->width() >= 36 && button->height() >= 36, "editor action icon or name missing");
}
// 只检查弹窗自身的可见操作；底层页面的就地编辑仍有独立的取消按钮。
inline bool hasDismissAction(QQuickItem *root) {
    if (!root->isVisible())
        return false;
    if (root->property("checkable").isValid()) {
        const auto text = root->property("text").toString();
        if (root->property("actionIcon").toInt() == 0xE711 || text == QStringLiteral("取消")
                || text == QStringLiteral("关闭") || text == QStringLiteral("我已保存"))
            return true;
    }
    for (auto *child : root->childItems())
        if (hasDismissAction(child))
            return true;
    return false;
}

// 验证可见文本与系统字形位于按钮内且互不覆盖，避免只设置了读屏名称。
inline bool showsDialogAction(QQuickItem *button) {
    auto *glyph = item(button, "dialogActionIcon");
    auto *label = item(button, "dialogActionLabel");
    if (!glyph || !label)
        return false;
    const auto code = button->property("actionIcon").toUInt();
    const auto text = button->property("text").toString();
    const auto iconRect = glyph->mapRectToItem(button, glyph->boundingRect());
    const auto textRect = label->mapRectToItem(button, label->boundingRect());
    return code && glyph->property("text").toString() == QString(QChar(char16_t(code)))
        && glyph->property("font").value<QFont>().family() == "Segoe MDL2 Assets"
        && !text.isEmpty() && label->property("text") == text && iconRect.left() >= 0
        && textRect.left() >= iconRect.right() + 4 && textRect.right() <= button->width() + 1;
}
// 逐个核对当前步骤实际显示的操作。隐藏的向导步骤、生成器预览工具均不计入。
inline int dialogActionCount(QQuickItem *part) {
    if (!part || !part->isVisible())
        return 0;
    if (part->property("actionIcon").toInt())
        return showsDialogAction(part) ? 1 : -1;
    int count = 0;
    for (auto *child : part->childItems()) {
        const int found = dialogActionCount(child);
        if (found < 0)
            return -1;
        count += found;
    }
    return count;
}
// 弹窗处于真实布局后，检查标题与关闭图标的垂直中心及右上角命中区。
inline bool showsDialogHeader(QQuickItem *root, const QString &title) {
    auto *heading = item(root, "dialogHeading");
    auto *close = item(root, "dialogClose");
    if (!heading || !close || heading->parentItem() != close->parentItem())
        return false;
    auto *bar = close->parentItem();
    return !title.isEmpty() && heading->property("text") == title
        && qAbs(heading->y() + heading->height() / 2 - close->y() - close->height() / 2) <= 1
        && close->width() >= 44 && close->height() >= 32 && close->y() <= 2
        && bar->width() - close->x() - close->width() <= 2;
}
} // namespace qtCheck
