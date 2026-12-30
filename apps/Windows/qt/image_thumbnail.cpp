// 从有界的内存缓冲区生成静态缩略图，不把文件名或外部资源路径传给图片插件。
#include "image_thumbnail.hpp"
#include <QBuffer>
#include <QImageReader>
#include <QXmlStreamReader>

namespace {
// SVG 只接受自包含图形；图片解码器不会接触 HTML 指定的外部文件。
bool selfContainedSvg(const QByteArray &bytes) {
    QXmlStreamReader xml(bytes);
    while (!xml.atEnd()) {
        xml.readNext();
        if (xml.isDTD() || xml.isProcessingInstruction() || xml.name() == u"image" || xml.name() == u"foreignObject")
            return false;
        if (xml.isStartElement()) {
            for (const auto &attribute : xml.attributes())
                if (attribute.name() == u"href" && !attribute.value().startsWith(u'#'))
                    return false;
        }
    }
    return !xml.hasError();
}
}

QString pngDataUrl(const QImage &image) {
    QByteArray png;
    QBuffer out(&png);
    if (image.isNull() || !out.open(QIODevice::WriteOnly) || !image.save(&out, "PNG"))
        return {};
    return QStringLiteral("data:image/png;base64,") + QString::fromLatin1(png.toBase64());
}

QString imageThumbnail(QByteArray &bytes, ThumbnailUse use) {
    if (bytes.isEmpty())
        return {};
    QBuffer input(&bytes);
    input.open(QIODevice::ReadOnly);
    QImageReader reader(&input);
    const auto format = reader.format();
    const bool attachment = use == ThumbnailUse::Attachment;
    const bool common = format == "ico" || format == "png" || format == "jpeg" || format == "webp" || format == "gif";
    const bool raster = attachment && (format == "bmp" || format == "tiff" || format == "tga" || format == "wbmp"
                                        || format == "icns" || format == "heic" || format == "heif" || format == "avif");
    if (!common && !raster && !(format == "svg" && selfContainedSvg(bytes)))
        return {};
    // 有的插件先解码整帧再缩放；在读像素之前按用途同时限制边长和总像素。
    const QSize size = reader.size();
    const int edge = attachment ? 16384 : 2048;
    if (size.isEmpty() || size.width() > edge || size.height() > edge
        || qint64(size.width()) * size.height() > 32 * 1024 * 1024)
        return {};
    const int side = attachment ? 216 : 48;
    // 极窄图片按比例缩放时短边可能取整为零。小位图保留原像素，矢量图按显示尺寸栅格化。
    auto target = [side](QSize source) {
        return source.scaled(side, side, Qt::KeepAspectRatio).expandedTo(QSize(1, 1));
    };
    if (format == "svg" || size.width() > side || size.height() > side)
        reader.setScaledSize(target(size));
    reader.setAutoTransform(attachment);
    auto image = reader.read();
    // 部分插件忽略请求尺寸，旋转后的方向也可能改变。只在实际超限时再缩放一次。
    if (image.width() > side || image.height() > side)
        image = image.scaled(target(image.size()), Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    return pngDataUrl(image);
}
