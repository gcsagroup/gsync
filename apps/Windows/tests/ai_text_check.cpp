// 验证 QML 归纳与 C++ 请求使用相同的长度边界，不创建窗口或请求外部模型。
#include "ai_request_text.hpp"
#include <QCoreApplication>
#include <QFile>
#include <QJSEngine>
#include <iostream>

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    if (argc != 2) return 2;
    QFile script(app.arguments().at(1));
    if (!script.open(QIODevice::ReadOnly)) return 2;
    QJSEngine engine;
    auto result = engine.evaluate(QString::fromUtf8(script.readAll()) + QString::fromUtf8(R"JS(
        const digest = {themes:[{text:"主题"}], differences:[{text:"差异"}]};
        const rows = [{title:"本地标题", analysis:{status:"complete",summary:"摘要"}},
                      {analysis:{status:"failed",summary:"不可用"}}];
        if (readingContext(digest, rows) !== "主题\n差异\n摘要") throw Error("阅读范围有误");
        const prefix = "x".repeat(15999);
        const later = {get text() { throw Error("已满仍读取后续内容"); }};
        if (readingContext({themes:[{text:prefix + "😀"}, later]}, []) !== prefix)
            throw Error("摘要截断了代理对");
        if (readingContext({themes:[{text:prefix}]}, rows) !== prefix + "\n")
            throw Error("分隔符未计入长度");
    )JS"));
    if (result.isError()) {
        std::cerr << result.toString().toStdString() << '\n';
        return 1;
    }
    const QString prefix(1599, u'x');
    const auto value = prefix + QStringLiteral("😀!");
    if (aiRequestText(value, 1600) != prefix.toStdString()) return 1;
    if (aiRequestText(value, 1601) != (prefix + QStringLiteral("😀")).toStdString()) return 1;
    return aiRequestText(value, 0).empty() ? 0 : 1;
}
