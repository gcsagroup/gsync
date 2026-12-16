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
    // 首次显示前安装共享的原生窗口边界，系统文件选择器与模态窗口继续管理自己的外框。
    Q_INVOKABLE void prepareDesktopWindow(QWindow *window);
    QWindow *owner{};
    // 选择器从会话给出的本地目录开始，只返回用户确认的文件，取消时返回空字符串。
    Q_INVOKABLE virtual QString chooseVault(bool save, const QString &title, const QString &directory);
    Q_INVOKABLE virtual QString chooseFile(bool save, const QString &title, const QString &filter,
                                   const QString &suggested = {});
    // 用户取消时返回空路径，调用方仅在选定目录后提交操作；验收时可提供隔离目录。
    Q_INVOKABLE virtual QString chooseFolder(const QString &current);
    Q_INVOKABLE QString fileName(const QString &path) const;
    // 仅在私有剪贴板写入成功后返回 true。界面验收可替换为内存接收端，避免覆盖用户剪贴板。
    Q_INVOKABLE virtual bool copy(const QString &text);
    Q_INVOKABLE bool openWeb(const QString &address);
    // 将用户选择的导出目录作为文件 URL 交给系统，只打开已存在的目录。
    Q_INVOKABLE bool openFolder(const QString &directory);
    Q_INVOKABLE QString password(int length, int groups);
};
