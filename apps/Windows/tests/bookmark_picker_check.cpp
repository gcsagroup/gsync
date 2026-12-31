// 在 Qt 脚本引擎中验证网页选择器，字段读取计数用于区分复用索引与反复扫描原始属性。
#include <QCoreApplication>
#include <QFile>
#include <QJSEngine>
#include <iostream>

int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    if (argc != 2) return 2;
    QFile file(app.arguments().at(1));
    if (!file.open(QIODevice::ReadOnly)) return 2;
    auto source = QString::fromUtf8(file.readAll());
    source.remove(".pragma library");
    QJSEngine engine;
    const auto result = engine.evaluate(source + QString::fromUtf8(R"JS(
        let reads = 0;
        const first = {get title() { ++reads; return "Manual"; }, url: "https://site/A"};
        const second = {title: "另一个网页", url: "https://site/a"};
        const rows = [first, second], search = createSearch(rows);
        if (search("") !== rows || reads !== 0) throw Error("空筛选提前建索引");
        const both = search("site/a");
        if (both.length !== 2 || both[0] !== first || both[1] !== second) throw Error("网址匹配顺序或身份错误");
        if (search("manual")[0] !== first || search("alhttps").length || reads !== 1)
            throw Error("未复用索引或跨字段误匹配");
        const selected = new Set([first.url, "https://gone"]);
        const next = retained(rows, selected);
        if (next.size !== 1 || !next.has(first.url) || selected.size !== 2 || retained([second], next).size)
            throw Error("刷新时混淆路径大小写或保留失效勾选");
        if (createSearch([second])("manual").length) throw Error("快照间泄漏旧索引");
    )JS"));
    if (!result.isError()) return 0;
    std::cerr << result.toString().toStdString() << '\n';
    return 1;
}
