// 系统对话框与本机操作的 Qt 入口，文件类型约束和用户选择在这里交给原生窗口处理。
#include "ui_tools.hpp"
#include <QApplication>
#include <QLibraryInfo>
#include <QQuickStyle>
#include <QTranslator>
#include <QDesktopServices>
#include <QFileDialog>
#include <QFileInfo>
#include <QUrl>
#include "login_actions.hpp"
#include "private_clipboard.hpp"
#include "picker_presentation.hpp"

void UiTools::configure(QApplication &app) {
    QQuickStyle::setStyle("FluentWinUI3");
    auto translator = new QTranslator(&app);
    if (translator->load("qt_zh_CN", QLibraryInfo::path(QLibraryInfo::TranslationsPath)))
        app.installTranslator(translator);
}

namespace {
// Qt Quick 主窗没有 QWidget 父级。显示前显式关联原生宿主，避免 Qt 从随焦点变化的活动窗口猜测所有者。
QString runPicker(QFileDialog &dialog, QWindow *owner) {
    if (!owner || !owner->isVisible() || !dialog.winId())
        return {};
    dialog.windowHandle()->setTransientParent(owner);
    PickerPresentation presentation(reinterpret_cast<HWND>(owner->winId()));
    return dialog.exec() == QDialog::Accepted ? dialog.selectedFiles().value(0) : QString{};
}
} // namespace

QString UiTools::chooseVault(bool save, const QString &title, const QString &directory) {
    // 首次显示前确定目录，避免 Shell 先打开程序目录再跳转，也不预填当前库名以免误覆盖。
    QFileDialog dialog(nullptr, title, directory);
    dialog.setOption(QFileDialog::HideNameFilterDetails);
    dialog.setNameFilter(tr("Gsync 保险库 (*.gsync)"));
    dialog.setFileMode(save ? QFileDialog::AnyFile : QFileDialog::ExistingFile);
    dialog.setAcceptMode(save ? QFileDialog::AcceptSave : QFileDialog::AcceptOpen);
    // 由原生保存窗口补齐扩展名，使覆盖确认和实际写入使用同一路径。
    if (save)
        dialog.setDefaultSuffix(QStringLiteral("gsync"));
    return runPicker(dialog, owner);
}
QString UiTools::chooseFile(bool save, const QString &title, const QString &filter, const QString &suggested) {
    QFileDialog dialog(nullptr, title, {}, filter);
    dialog.setFileMode(save ? QFileDialog::AnyFile : QFileDialog::ExistingFile);
    dialog.setAcceptMode(save ? QFileDialog::AcceptSave : QFileDialog::AcceptOpen);
    if (!suggested.isEmpty())
        dialog.selectFile(suggested);
    return runPicker(dialog, owner);
}
QString UiTools::chooseFolder(const QString &current) {
    QFileDialog dialog(nullptr, tr("选择目录"), current);
    dialog.setFileMode(QFileDialog::Directory);
    dialog.setOption(QFileDialog::ShowDirsOnly);
    return runPicker(dialog, owner);
}
QString UiTools::fileName(const QString &path) const { return QFileInfo(path).completeBaseName(); }
bool UiTools::copy(const QString &text) {
    auto value = text.toStdWString();
    pb::ui::WipeBuffer wipe{value};
    return owner && !value.empty() && pb::ui::copyPrivateText(reinterpret_cast<HWND>(owner->winId()), value);
}
bool UiTools::openWeb(const QString &address) {
    const auto safe = pb::ui::loginWebsite(address.toStdString());
    return !safe.empty() && QDesktopServices::openUrl(QUrl(QString::fromStdWString(safe)));
}
bool UiTools::openFolder(const QString &directory) {
    const QFileInfo folder(directory);
    return folder.isAbsolute() && folder.isDir() && QDesktopServices::openUrl(QUrl::fromLocalFile(folder.absoluteFilePath()));
}
QString UiTools::password(int length, int groups) {
    try {
        auto value = pb::ui::generateLoginPassword(length, groups);
        pb::ui::WipeBuffer wipe{value};
        return QString::fromStdWString(value);
    } catch (const pb::Fault &) {
        return {};
    }
}
