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

void UiTools::configure(QApplication &app) {
    QQuickStyle::setStyle("FluentWinUI3");
    auto translator = new QTranslator(&app);
    if (translator->load("qt_zh_CN", QLibraryInfo::path(QLibraryInfo::TranslationsPath)))
        app.installTranslator(translator);
}

QString UiTools::chooseFile(bool save, const QString &title, const QString &filter, const QString &suggested) {
    return save ? QFileDialog::getSaveFileName(nullptr, title, suggested, filter)
                : QFileDialog::getOpenFileName(nullptr, title, suggested, filter);
}
QString UiTools::chooseFolder(const QString &current) {
    return QFileDialog::getExistingDirectory(nullptr, tr("选择目录"), current);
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
