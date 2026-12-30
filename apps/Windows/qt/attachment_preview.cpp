// 密码附件只将缩小后的图片交给界面。类型图标按扩展名向 Windows 查询，不导出文件或运行附件。
#include "session.hpp"
#include "attachment_blocks.hpp"
#include "image_thumbnail.hpp"
#include "login_actions.hpp"
#include <QFile>
#include <QFileInfo>
#include <QMimeDatabase>
#include <shellapi.h>

namespace {
QString fileTypeIcon(QString suffix) {
    // Shell 只获得合成的文件名，原文件的完整路径、名称和内容均不参与关联查询。
    if (suffix.size() > 32 || !std::ranges::all_of(suffix, [](QChar c) { return c.isLetterOrNumber(); }))
        suffix.clear();
    auto name = (QStringLiteral("file.") + suffix).toStdWString();
    const auto com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    SHFILEINFOW info{};
    QImage image;
    if (SHGetFileInfoW(name.c_str(), FILE_ATTRIBUTE_NORMAL, &info, sizeof(info),
                       SHGFI_USEFILEATTRIBUTES | SHGFI_ICON | SHGFI_LARGEICON) && info.hIcon) {
        image = QImage::fromHICON(info.hIcon);
        DestroyIcon(info.hIcon);
    }
    if (SUCCEEDED(com))
        CoUninitialize();
    return pngDataUrl(image);
}

QString fileThumbnail(pb::Vault &vault, const QString &owner, const QString &revision, const QString &part, const QString &path) {
    if (path.isEmpty()) {
        auto data = vault.attachment(owner.toStdString(), part.toStdString(), revision.toStdString());
        pb::ui::WipeBuffer wipe{data};
        auto bytes = QByteArray::fromRawData(reinterpret_cast<const char *>(data.data()), data.size());
        return imageThumbnail(bytes, ThumbnailUse::Attachment);
    }
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly) || file.size() > qint64(pb::attachmentBlocks::maximum))
        return {};
    auto bytes = file.read(pb::attachmentBlocks::maximum + 1);
    pb::ui::WipeBuffer wipe{bytes};
    if (!file.atEnd() || bytes.size() > qint64(pb::attachmentBlocks::maximum))
        return {};
    return imageThumbnail(bytes, ThumbnailUse::Attachment);
}
} // namespace

// 草稿可能尚无修订。已保存的图片只使用详情页指定的修订，防止同一附件被替换后显示错图。
uint Session::requestAttachmentPreview(QString owner, QString revision, QString part, QString name, QString draftPath) {
    if (!logins_ || name.isEmpty() || (draftPath.isEmpty() && revision.isEmpty()))
        return 0;
    const uint request = ++previewRequest_;
    // 列表刷新或切库时只承认原代次、原卡片的回调。队列使用弱引用，避免延长旧库的生命周期。
    previewPool_.start([this, epoch = generation_, books = std::weak_ptr(logins_), request, owner, revision, part, name, draftPath] {
        const auto vault = books.lock();
        if (!vault)
            return;
        QString image;
        const auto mime = QMimeDatabase().mimeTypeForFile(name, QMimeDatabase::MatchExtension);
        // 无扩展名或未知后缀也可能是粘贴保存的图片；由解码器核对内容。
        if (mime.name().startsWith("image/") || mime.isDefault()) {
            try {
                image = fileThumbnail(*vault, owner, revision, part, draftPath);
            } catch (const std::exception &) {
                // 附件在预览期间被替换或暂不可读，仍显示文件类型，其他卡片不受影响。
            }
        }
        const bool thumbnail = !image.isEmpty();
        if (!thumbnail)
            image = fileTypeIcon(QFileInfo(name).suffix());
        QMetaObject::invokeMethod(this, [this, epoch, request, image, thumbnail] {
            if (generation_ == epoch && opened())
                Q_EMIT attachmentPreviewReady(request, image, thumbnail);
        }, Qt::QueuedConnection);
    });
    return request;
}
