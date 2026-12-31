// 在内存中生成带透明边框和镂空的图像，验证所有托盘尺寸使用相同的原始轮廓。
#include "service_tray_layers.hpp"
#include <QPainter>

int main() {
    QImage source(256, 256, QImage::Format_ARGB32_Premultiplied);
    source.fill(Qt::transparent);
    if (!serviceTray::baseLayers({}).isEmpty() || !serviceTray::baseLayers(source).isEmpty()) return 1;
    const QRect bounds(24, 36, 200, 184);
    {
        QPainter painter(&source);
        painter.fillRect(bounds, Qt::blue);
        painter.setCompositionMode(QPainter::CompositionMode_Source);
        painter.fillRect(QRect(80, 80, 64, 64), Qt::transparent);
        painter.fillRect(QRect(0, 0, 1, 1), QColor(0, 0, 0, 4));
    }
    const auto layers = serviceTray::baseLayers(source);
    const QList<int> sizes{16, 20, 24, 32, 40, 48, 64};
    if (layers.size() != sizes.size()) return 2;
    for (int i = 0; i < sizes.size(); ++i) {
        const auto expected = source.copy(bounds).scaled(sizes[i], sizes[i], Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
        if (layers[i] != expected) return 3;
        // 绘制下一帧不能改变缓存中的背景或透明度。
        auto frame = layers[i];
        frame.fill(Qt::red);
        if (layers[i] != expected) return 4;
    }
}
