#pragma once
// 系统文件选择器、外部网址和私有剪贴板的 Qt 边界。打开、保存和选择目录是不同的授权动作。
#include <QObject>
#include <QWindow>
class QApplication;
class UiTools : public QObject {
    Q_OBJECT
  public:
    using QObject::QObject;
    // 两个入口和界面验收共享简体中文标准按钮及 Fluent 主题。
    static void configure(QApplication &app);
    QWindow *owner{};
    Q_INVOKABLE QString chooseFile(bool save, const QString &title, const QString &filter,
                                   const QString &suggested = {});
    Q_INVOKABLE QString chooseFolder(const QString &current);
    Q_INVOKABLE QString fileName(const QString &path) const;
    Q_INVOKABLE bool copy(const QString &text);
    Q_INVOKABLE bool openWeb(const QString &address);
    Q_INVOKABLE QString password(int length, int groups);
};
