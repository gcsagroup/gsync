// 用实际 Qt 脚本引擎验证模型菜单与问答请求的文本契约，不创建窗口或请求外部模型。
#include "ai_request_text.hpp"
#include <QCoreApplication>
#include <QFile>
#include <QJSEngine>
#include <iostream>

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    if (argc != 3) return 2;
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
    // 同一个显示名可能对应不同服务 ID，不能把候选标签或合并后的拼写传回服务。
    QFile names(app.arguments().at(2));
    if (!names.open(QIODevice::ReadOnly)) return 2;
    auto source = QString::fromUtf8(names.readAll());
    source.remove(".pragma library");
    result = engine.evaluate(source + QString::fromUtf8(R"JS(
        const models = modelIndex(["gpt-6:astra","gpt-6-astra","gpt-6:astra","org/custom_A","deepseek-r1"]);
        if (models.ids.length !== 4 || matchingIds(models, " ") !== models.ids) throw Error("候选去重失败");
        for (const id of models.ids.slice(0,2))
            if (models.labels.get(id) !== id) throw Error("同名模型无法区分");
        if (models.labels.get("deepseek-r1") !== "DeepSeek R1") throw Error("模型显示错误");
        if (matchingIds(models, "GPT 6_Astra").join(",") !== "gpt-6:astra,gpt-6-astra")
            throw Error("筛选改变了模型身份或顺序");
        if (matchingIds(models, "custom a")[0] !== "org/custom_A") throw Error("自定义 ID 被改写");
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
