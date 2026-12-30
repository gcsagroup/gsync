// 验证交付给界面的真实 PNG 尺寸。保留极窄附件，不放大小图，不绕过站点图标上限。
#include "image_thumbnail.hpp"
#include <QBuffer>
#include <QCoreApplication>
#include <iostream>

namespace {
bool check(QSize source, ThumbnailUse use, QSize expected) {
    QImage fixture(source, QImage::Format_RGB32);
    fixture.fill(Qt::red);
    QByteArray bytes;
    QBuffer buffer(&bytes);
    if (!buffer.open(QIODevice::WriteOnly) || !fixture.save(&buffer, "PNG")) return false;
    buffer.close();
    const auto url = imageThumbnail(bytes, use);
    if (expected.isEmpty()) return url.isEmpty();
    if (!url.startsWith("data:image/png;base64,")) return false;
    const auto image = QImage::fromData(QByteArray::fromBase64(url.section(',', 1).toLatin1()), "PNG");
    if (image.size() == expected) return true;
    std::cerr << "缩略图尺寸异常 " << image.width() << 'x' << image.height() << '\n';
    return false;
}
}

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    using enum ThumbnailUse;
    if (!check({8, 4}, Attachment, {8, 4}) || !check({8, 4}, SiteIcon, {8, 4})) return 1;
    if (!check({2048, 1}, SiteIcon, {48, 1}) || !check({1, 4096}, Attachment, {1, 216})) return 1;
    if (!check({2049, 2}, SiteIcon, {}) || !check({640, 320}, Attachment, {216, 108})) return 1;
    QByteArray damaged("not a valid image");
    return imageThumbnail(damaged, Attachment).isEmpty() ? 0 : 1;
}
