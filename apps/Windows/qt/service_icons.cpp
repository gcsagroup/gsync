// 同步服务的图标仅在 Qt 主线程合成。窗口保留原资源的留白，托盘独立使用满幅副本。
#include "service.hpp"
#include <QPainter>
#include <QPainterPath>

namespace {
// 直接从大图裁切再缩小，避免将 14 像素的小图二次放大。忽略抗锯齿留下的极淡孤立像素，
// 只取整体外接矩形，内部图案、圆角与透明度均保留。
QImage traySource() {
    const auto source = QIcon(QStringLiteral(":/Gsync.ico")).pixmap(QSize(256, 256), 1.0).toImage();
    QRect bounds;
    for (int y = 0; y < source.height(); ++y) {
        for (int x = 0; x < source.width(); ++x) {
            if (qAlpha(source.pixel(x, y)) > 4)
                bounds |= QRect(x, y, 1, 1);
        }
    }
    return bounds.isEmpty() ? source : source.copy(bounds);
}

// 高光绕图标中心匀速走正圆。每一瓣先旋转再沿同一半径平移，不依赖锁的轮廓。
QPixmap trayHighlight(qreal progress) {
    QPainterPath petal(QPointF(-8, 0));
    petal.cubicTo(-2, -5.8, 2, -5.8, 8, 0);
    petal.cubicTo(2, 5.8, -2, 5.8, -8, 0);
    constexpr qreal glowRadius = 9;
    QRadialGradient glow(0, 0, glowRadius);
    glow.setColorAt(0, QColor(37, 255, 232, 230));
    glow.setColorAt(1, QColor(14, 245, 207, 0));

    // 从尾部向前绘制，lag 表示与最亮一瓣相差的圈数。
    struct Highlight { qreal lag, scale, opacity; QRgb color; };
    static constexpr Highlight trail[] = {
        {0.165, 0.40, 0.20, 0x01bdae}, {0.130, 0.51, 0.40, 0x02deb9},
        {0.094, 0.66, 0.66, 0x06f4cf}, {0.050, 0.82, 0.91, 0x3bffdf},
        {0.000, 1.00, 1.00, 0xd0fff5}
    };
    QPixmap overlay(256, 256);
    overlay.fill(Qt::transparent);
    QPainter painter(&overlay);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(Qt::NoPen);
    painter.scale(overlay.width() / 100.0, overlay.height() / 100.0);
    painter.translate(50, 50);
    for (const auto &part : trail) {
        painter.save();
        painter.rotate(360 * (progress - part.lag));
        painter.translate(0, -41);
        painter.scale(part.scale, part.scale);
        painter.setOpacity(part.opacity);
        painter.setBrush(glow);
        painter.drawEllipse(QPointF(), glowRadius, glowRadius);
        painter.fillPath(petal, QColor::fromRgb(part.color));
        painter.restore();
    }
    painter.end();
    return overlay;
}

// 静态状态沿用右下角标记，在目标尺寸上绘制以保留小图的清晰度。
void paintBadge(QPainter &painter, const QIcon &status, int size) {
    const int badge = qRound(size * 0.48);
    status.paint(&painter, QRect(size - badge, size - badge, badge, badge));
}
} // namespace

QIcon DavService::windowIcon() const {
    const QIcon brand(QStringLiteral(":/Gsync.ico"));
    const QIcon status(QStringLiteral(":") + statusIcon().path());
    QIcon result;
    for (int size : {16, 20, 24, 32, 40, 48, 64, 128, 256}) {
        QPixmap layer(size, size);
        layer.fill(Qt::transparent);
        QPainter painter(&layer);
        brand.paint(&painter, layer.rect());
        paintBadge(painter, status, size);
        painter.end();
        result.addPixmap(layer);
    }
    return result;
}

QIcon DavService::trayIcon(std::optional<qreal> progress) const {
    static const QImage source = traySource();
    const bool rotating = progress.has_value() && running() && !stopping();
    const auto overlay = rotating ? trayHighlight(*progress) : QPixmap();
    const QIcon status(QStringLiteral(":") + statusIcon().path());
    QIcon result;
    for (int size : {16, 20, 24, 32, 40, 48, 64}) {
        auto layer = QPixmap::fromImage(source.scaled(size, size, Qt::IgnoreAspectRatio, Qt::SmoothTransformation));
        QPainter painter(&layer);
        if (rotating) {
            // 只叠色，不改变托盘的透明轮廓。高光可自然掠过锁身边缘。
            painter.setCompositionMode(QPainter::CompositionMode_SourceAtop);
            painter.drawPixmap(0, 0, overlay.scaled(layer.size(), Qt::IgnoreAspectRatio, Qt::SmoothTransformation));
        } else {
            paintBadge(painter, status, size);
        }
        painter.end();
        result.addPixmap(layer);
    }
    return result;
}
