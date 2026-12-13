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
} // namespace qtCheck
