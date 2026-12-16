// 用临时保险库和回环模型验证 Qt 设置、目录范围、摘要回读及显式分类。
#include "qt_dialog_checks.hpp"
#include "qt_ui_checks.hpp"
#include "session.hpp"
#include <QSignalSpy>

namespace qtCheck {
void exerciseBookmarkAI(QQuickWindow *window, Session &vault, const QString &previews) {
    const auto base = qEnvironmentVariable("PBSYNC_AI_TEST_URL");
    require(base.startsWith("http://127.0.0.1:"), "loopback AI fixture required");
    // 仅截取合成收藏与回环配置；等弹层完成进场动画再抓取真实窗口。
    auto screenshot = [&](const QString &name) {
        if (!previews.isEmpty()) {
            QTest::qWait(190);
            require(window->grabWindow().save(previews + "/" + name + ".png"), "AI preview capture failed");
        }
    };
    click(window, "configureAI");
    visibleItem(window, "aiEndpoint")->setProperty("text", base + "/openai/v1");
    visibleItem(window, "aiKey")->setProperty("text", "fixture-provider-token");
    auto *model = visibleItem(window, "aiModel");
    checkFormRow(window, {"aiModel", "aiFetchModels"});
    QSignalSpy models(&vault, &Session::aiModelsLoaded);
    click(window, "aiFetchModels");
    waitFor([&] { return !vault.busy(); }, "model request did not finish");
    require(models.count() == 1 && models.first().first().toStringList().contains("qa-z"), "model list missing");
    auto *choices = model->findChild<QObject *>("aiModelChoices");
    checkChoicePopup(model, choices);
    screenshot("ai-model-list");
    click(window, "aiModelChoice-qa-z");
    waitFor([&] { return !choices->property("visible").toBool(); }, "model row click did not dismiss list");
    require(model->property("text") == "qa-z", "model row click did not fill the editable field");
    // 长列表在靠近窗口下沿时朝上展开。末尾的已选模型应滚入视口，键盘确认不提交设置。
    QObject *settings = nullptr;
    for (auto *dialog : window->findChildren<QObject *>("aiSettingsDialog"))
        if (dialog->property("opened").toBool())
            settings = dialog;
    QStringList names;
    for (int i = 0; i < 16; ++i)
        names << QString("qa-%1").arg(i);
    names << "qa-z";
    require(settings && settings->setProperty("models", names),
            "failed to load long model list");
    click(window, "aiChooseModel");
    auto *longList = checkChoicePopup(model, choices);
    waitFor([&] { return longList->property("contentY").toReal() > 0; }, "last model was not scrolled into view");
    require(longList->mapToScene({0, longList->height()}).y() < model->mapToScene({}).y()
            && longList->property("contentHeight").toReal() > longList->height()
            && item(visibleItem(window, "aiModelChoice-qa-z"), "choiceCheck"), "long model list misplaced");
    screenshot("ai-model-scroll");
    QTest::keyClick(window, Qt::Key_Up);
    QTest::keyClick(window, Qt::Key_Down);
    QTest::keyClick(window, Qt::Key_Return);
    require(!choices->property("visible").toBool() && model->property("text") == "qa-z"
            && model->hasActiveFocus(), "model keyboard confirmation did not return to editing");
    screenshot("ai-settings");
    click(window, "aiSaveProfile");
    waitFor([&] { return !item(window->contentItem(), "aiEndpoint"); }, "model settings did not save");
    require(vault.aiProfile("")["model"] == "qa-z", "saved model not restored");

    auto add = [&](const QString &kind, const QString &title, const QString &parent, const QString &url = {}) {
        require(vault.save({{"kind", kind}, {"title", title}, {"parent", parent}, {"url", url}}), "AI fixture save failed");
        for (const auto &v : vault.entries(true, false, parent, title)) {
            const auto row = v.toMap();
            if (row["title"] == title) return row["id"].toString();
        }
        throw std::runtime_error("fixture entry not found");
    };
    const auto folder = add("folder", "AI 资料", "");
    const auto nested = add("folder", "观测资料", folder);
    const auto first = add("bookmark", "旅行手记", folder, base + "/long");
    const auto second = add("bookmark", "站点对照", nested, base + "/second");
    const auto incomplete = add("bookmark", "缺页资料", nested, base + "/broken");
    const auto outside = add("bookmark", "同址的另一条收藏", "", base + "/long");
    // 已展示的收藏若改过网址或修订，应在任何阅读或摘要写入前拒绝本次范围。
    vault.readBookmarksAI("selection", folder, {{outside, "old-revision"}});
    waitFor([&] { return !vault.busy(); }, "stale AI preview stayed busy");
    require(vault.error().contains(QStringLiteral("已变化")) && !vault.detail(true, outside).contains("analysis"),
            "stale AI selection was accepted");
    vault.clearError();
    click(window, "nav0");
    click(window, "folderTree-" + folder);
    click(window, "openWebTools");
    click(window, "webToolTab-ai");
    auto *scope = visibleItem(window, "aiScope");
    require(scope->property("currentIndex").toInt() == 1, "wrong initial AI scope");
    // 弹窗内的下拉框同样保留已选值；Esc 只收起列表，不关闭网页工具。
    click(window, "aiScope");
    checkChoicePopup(scope, scope->property("popup").value<QObject *>());
    QTest::keyClick(window, Qt::Key_Down);
    require(scope->property("highlightedIndex").toInt() == 2
            && item(visibleItem(window, "aiScope-option-1"), "choiceCheck"), "AI scope selection followed keyboard hover");
    QTest::keyClick(window, Qt::Key_Escape);
    require(scope->isVisible() && scope->property("currentIndex").toInt() == 1, "Escape committed AI scope");
    screenshot("ai-scope");
    // 单独修改设置不触发读取；已配置的模型从范围页一次确认即可开始。
    click(window, "aiEditSettings");
    require(visibleItem(window, "aiModel")->property("text") == "qa-z", "reading ignored saved model");
    QSignalSpy reports(&vault, &Session::aiReportReady);
    click(window, "aiSaveProfile");
    waitFor([&] { return !item(window->contentItem(), "aiEndpoint"); }, "settings stayed open");
    require(!vault.busy() && reports.isEmpty(), "saving settings started reading");
    click(window, "aiRead");
    waitFor([&] { return !vault.busy(); }, "AI reading did not finish");
    require(reports.count() == 1, "AI report missing");
    const auto result = reports.first().first().toMap();
    require(result["rows"].toList().size() == 3 && !result["digest"].toMap()["differences"].toList().isEmpty(),
            "wrong folder scope or digest");
    require(vault.detail(true, second)["analysis"].toMap()["status"] == "complete"
            && vault.detail(true, incomplete)["analysis"].toMap()["status"] == "pending"
            && !vault.detail(true, outside).contains("analysis"), "AI status leaked outside selected scope");
    require(vault.detail(true, first)["parent"] == folder, "analysis moved an item before confirmation");
    click(window, "aiArticle-" + incomplete);
    require(!item(window->contentItem(), "aiDestination"), "pending article can be classified");
    click(window, "aiMove-" + first);
    if (item(window->contentItem(), "aiNewFolder"))
        checkFormRow(window, {"aiDestination", "aiNewFolder"});
    auto *destination = visibleItem(window, "aiDestination");
    click(window, "aiDestination");
    checkChoicePopup(destination, destination->property("popup").value<QObject *>());
    const auto option = "aiDestination-option-" + destination->property("currentIndex").toString();
    require(visibleItem(window, option)->property("text") == destination->property("currentText"),
            "folder selection lost its display role");
    QTest::keyClick(window, Qt::Key_Escape);
    click(window, "aiToggleEvidence");
    require(visibleItem(window, "aiToggleEvidence")->property("text") == QStringLiteral("收起原文"),
            "article evidence did not expand");
    click(window, "aiToggleEvidence");
    screenshot("ai-review");
    click(window, "aiOpenDigest");
    visibleItem(window, "aiDigestBody");
    // 标签切换后要等首帧排版完成，来源按钮才位于用户看到的坐标。
    QSignalSpy digestFrame(window, &QQuickWindow::frameSwapped);
    window->update();
    waitFor([&] { return !digestFrame.isEmpty(); }, "digest layout did not render");
    click(window, "aiDigestSources-themes-0");
    visibleItem(window, "aiDigestSource-" + first);
    screenshot("ai-digest");
    // 在同一弹窗切换归纳和分类，不能重置用户尚未提交的勾选。
    click(window, "aiOpenReview");
    require(visibleItem(window, "aiMove-" + first)->property("checked").toBool(), "digest reset selection");
    click(window, "aiApply");
    waitFor([&] { return !vault.busy(); }, "AI move did not finish");
    require(vault.detail(true, first)["parent"] != folder && vault.detail(true, second)["parent"] == nested,
            "classification did not move only the checked item");
    click(window, "dialogClose");
    waitFor([&] { return !item(window->contentItem(), "aiScope"); }, "AI dialog stayed open");
    click(window, "nav2");
}
}
