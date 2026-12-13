#pragma once
// Windows 界面验收共用的可见控件查找、真实鼠标点击与图标检查。
#include <QQuickItem>
#include <QQuickWindow>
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
    QTest::mouseClick(w, Qt::LeftButton, {}, control->mapToScene(control->boundingRect().center()).toPoint());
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
