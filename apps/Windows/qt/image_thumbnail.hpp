#pragma once
// 网页图标和附件共用内存解码器；各入口保留各自的格式与像素上限。
#include <QImage>
#include <QString>

enum class ThumbnailUse { SiteIcon, Attachment };
// 仅解码受支持格式的首帧。位图不放大，极窄图短边至少保留一个像素。解码失败或超限返回空字符串。
QString imageThumbnail(QByteArray &bytes, ThumbnailUse use);
// 将已经缩小的图像作为内存 PNG 交给 Qt Quick，不创建明文临时文件。
QString pngDataUrl(const QImage &image);
