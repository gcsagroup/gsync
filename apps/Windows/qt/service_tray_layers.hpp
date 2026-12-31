#pragma once
// 服务托盘的静态底图只依赖包内图标。窗口图标仍需原始留白，不共用裁剪结果。
#include <QImage>
#include <QList>

namespace serviceTray {
// 忽略孤立的极淡像素，保留轮廓内部的透明区域。所有尺寸均由原图缩小，避免多次采样。
inline QList<QImage> baseLayers(const QImage &source) {
    if (source.isNull()) return {};
    const auto image = source.convertToFormat(QImage::Format_ARGB32_Premultiplied);
    QRect bounds;
    for (int y = 0; y < image.height(); ++y) {
        const auto *row = reinterpret_cast<const QRgb *>(image.constScanLine(y));
        for (int x = 0; x < image.width(); ++x)
            if (qAlpha(row[x]) > 4) bounds |= QRect(x, y, 1, 1);
    }
    if (bounds.isEmpty()) return {};
    const auto cropped = image.copy(bounds);
    QList<QImage> layers;
    for (const int size : {16, 20, 24, 32, 40, 48, 64})
        layers.append(cropped.scaled(size, size, Qt::IgnoreAspectRatio, Qt::SmoothTransformation));
    return layers;
}
} // namespace serviceTray
