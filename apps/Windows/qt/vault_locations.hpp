#pragma once
// 最近位置只为首页和选择器提供提示。不得从损坏记录推断当前工作目录或自动修改原文件。
#include "sql_vault.hpp"
#include <QDir>
#include <QFile>
#include <QUrl>

namespace vaultLocations {
// 在同一个打开的文件上限量读取。路径必须是完整的单行 UTF-8，不能用替换字符悄悄换成另一个文件。
inline QString read(const pb::Path &path) {
    constexpr qint64 limit = 128 * 1024;
    QFile file(QString::fromStdWString(path.native()));
    if (!file.open(QIODevice::ReadOnly) || file.isSequential() || file.size() > limit)
        return {};
    const auto bytes = file.read(limit + 1);
    if (file.error() != QFile::NoError || !file.atEnd() || bytes.size() > limit || !bytes.isValidUtf8())
        return {};
    for (const char byte : bytes)
        if (static_cast<unsigned char>(byte) < 0x20 || byte == 0x7f)
            return {};
    return QString::fromUtf8(bytes);
}

// 本地库可以尚未创建。相对路径和 WebDAV 地址均不能作为文件选择器的起始目录。
inline QString vaultParent(const QString &file) {
    const pb::Path path(file.toStdWString());
    if (!path.is_absolute() || !pb::SqlVault::hasFileSuffix(path))
        return {};
    return QDir::fromNativeSeparators(QString::fromStdWString(path.parent_path().native()));
}

// 远端仅恢复无内嵌身份的服务器地址。保留原始拼写以匹配现有记录，实际连接仍由传输层校验。
inline QString recent(const pb::Path &profile) {
    const QString value = read(profile / L"last-location");
    if (!value.startsWith("https://", Qt::CaseInsensitive) && !value.startsWith("http://", Qt::CaseInsensitive))
        return vaultParent(value).isEmpty() ? QString{} : value;
    const QUrl url(value);
    if (!url.isValid() || url.host().isEmpty() || url.authority().contains('@') || url.port() == 0 ||
        url.hasQuery() || url.hasFragment() || value.contains('\\'))
        return {};
    return value;
}
} // namespace vaultLocations
