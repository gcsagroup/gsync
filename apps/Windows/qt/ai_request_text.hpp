#pragma once
// 只处理模型请求中已有授权的历史和摘要，文本上限以 Qt 与 QML 共用的 UTF-16 单元计。
#include <QString>
#include <string>

// 保留完整的 Unicode 标量，防止多轮对话在截断处把补充平面字符变成问号。
inline std::string aiRequestText(QStringView value, qsizetype limit) {
    if (limit <= 0) return {};
    if (value.size() > limit) {
        if (value.at(limit - 1).isHighSurrogate()) --limit;
        value = value.left(limit);
    }
    return value.toUtf8().toStdString();
}
