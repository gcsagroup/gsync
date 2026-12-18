// 用临时保险库和回环模型验证导航、对话、模型切换、目录范围、摘要回读及显式分类。
#include "qt_dialog_checks.hpp"
#include "qt_ui_checks.hpp"
#include "session.hpp"
#include <QSignalSpy>

namespace qtCheck {
namespace {
// 首次展开时列表应在多行输入框上方，取消选择不能中断当前对话。
void checkModelMenu(QQuickWindow *window, Session &vault, const std::function<void(const QString &)> &screenshot) {
    auto *composer = visibleItem(window, "aiComposer");
    auto *button = visibleItem(window, "aiModelSwitch");
    auto *menu = button->findChild<QObject *>("aiSwitchChoices");
    auto *prompt = visibleItem(window, "aiPrompt");
    auto *send = visibleItem(window, "aiSend");
    const auto shortHeight = composer->height();
    const QString draft = QStringLiteral("请举个例子，\n说说怎么核对。");
    prompt->setProperty("text", draft);
    waitFor([&] { return composer->height() > shortHeight; }, "composer did not grow with draft");
    require(menu && composer->isAncestorOf(button) && button->property("text") == "qa-z"
            && qAbs(button->mapToScene(button->boundingRect().center()).y()
                    - send->mapToScene(send->boundingRect().center()).y()) < 1
            && button->x() + button->width() < send->x(), "model switch misplaced in composer");
    click(window, "aiModelSwitch");
    waitFor([&] { return !vault.busy() && menu->property("opened").toBool(); }, "model menu did not open");
    auto *current = visibleItem(window, "aiModelChoice-qa-z");
    require(item(current, "choiceCheck") && current->mapToScene({0, current->height()}).y() < composer->mapToScene({}).y(),
            "current model not marked or menu covered draft");
    screenshot("ai-model-switch");
    QTest::keyClick(window, Qt::Key_Escape);
    require(!menu->property("visible").toBool() && vault.aiProfile("")["model"] == "qa-z"
            && prompt->property("text") == draft, "dismissing menu changed model or draft");
}

// 阅读后用缓存列表切换模型。窗口保留消息和草稿，服务端只收到新问题。
void exerciseModelSwitch(QQuickWindow *window, Session &vault, const QString &base) {
    auto *button = visibleItem(window, "aiModelSwitch");
    auto *menu = button->findChild<QObject *>("aiSwitchChoices");
    auto *prompt = visibleItem(window, "aiPrompt");
    auto *messages = visibleItem(window, "aiMessages");
    auto *composer = visibleItem(window, "aiComposer");
    const auto shortHeight = composer->height();
    const auto before = messages->property("count").toInt();
    const QString draft = QStringLiteral("换个模型\n继续提问");
    prompt->setProperty("text", draft);
    waitFor([&] { return composer->height() > shortHeight; }, "multiline draft not displayed");
    QSignalSpy listings(&vault, &Session::aiModelsLoaded);
    click(window, "aiModelSwitch");
    click(window, "aiModelChoice-qa-a");
    const auto profile = vault.aiProfile("");
    require(menu && listings.isEmpty() && profile["model"] == "qa-a" && profile["endpoint"] == base + "/openai/v1"
            && profile["key"] == "fixture-provider-token" && button->property("text") == "qa-a"
            && prompt->property("text") == draft && messages->property("count") == before,
            "quick switch lost chat, draft, settings or cached models");
    QSignalSpy replies(&vault, &Session::aiAnswered);
    QTest::keyClick(window, Qt::Key_Return);
    waitFor([&] { return !vault.busy(); }, "switched model did not finish");
    require(replies.size() == 1 && replies.first().first() == "新模型已收到问题。", "model switch leaked prior context");

    // 换地址后旧列表失效。新服务不支持列出模型时仍保留手填的名称和草稿，允许重新设置。
    click(window, "configureAI");
    visibleItem(window, "aiEndpoint")->setProperty("text", base + "/v1?case=empty");
    click(window, "aiSaveProfile");
    waitFor([&] { return !item(window->contentItem(), "aiEndpoint"); }, "new service not saved");
    prompt->setProperty("text", draft);
    click(window, "aiModelSwitch");
    waitFor([&] { return !vault.busy() && !menu->property("visible").toBool(); }, "failed model list remained open");
    require(!vault.error().isEmpty() && listings.isEmpty() && vault.aiProfile("")["model"] == "qa-a"
            && prompt->property("text") == draft && button->isEnabled(), "empty model list discarded selection or draft");
    vault.clearError();
}
}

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
    // 切换期间只让当前页出现面图；动画未结束即改向，最终位置必须与末次点击一致。
    auto *marker = visibleItem(window, "navigationSelection");
    auto aligned = [&](const QString &name) {
        auto *target = visibleItem(window, name);
        return qAbs(marker->mapToScene({}).y() - target->mapToScene({}).y()) < 0.1;
    };
    for (const auto *name : {"nav2", "nav0", "nav1", "nav3"}) {
        click(window, name);
        for (int i = 0; i < 4; ++i) {
            const auto tab = "nav" + QString::number(i);
            auto *art = item(window->contentItem(), tab + "Artwork");
            require((art != nullptr) == (tab == name) && (!art || art->property("status").toInt() == 1),
                    "navigation filled artwork mismatch");
        }
    }
    waitFor([&] { return aligned("nav3"); }, "navigation indicator missed AI assistant");
    screenshot("ai-empty");
    auto *gear = visibleItem(window, "configureAI");
    require(gear->property("glyph") == QStringLiteral("\uE713") && gear->property("label") == "模型设置"
            && !item(gear, "dialogActionLabel") && visibleItem(window, "aiModelSwitch")->property("text") == "选择模型",
            "unconfigured composer or icon-only settings action missing");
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

    // 单一对话随切页保留；普通问题不提示选收藏，截断回复时保留原问题供重试。
    auto *prompt = visibleItem(window, "aiPrompt");
    auto *messages = visibleItem(window, "aiMessages");
    QSignalSpy answers(&vault, &Session::aiAnswered);
    QSignalSpy requests(&vault, &Session::aiBookmarksRequested);
    require(!item(window->contentItem(), "aiNewChat") && !item(window->contentItem(), "aiScopeChoices"),
            "empty chat has a permanent selector or new conversation action");
    auto ask = [&](const QString &text) {
        prompt->setProperty("text", text);
        click(window, "aiSend");
        waitFor([&] { return !vault.busy(); }, "chat did not finish");
    };
    ask("给我一个阅读建议");
    require(answers.size() == 1 && messages->property("count") == 2, "first chat answer missing");
    click(window, "nav0");
    click(window, "nav3");
    ask("然后呢");
    require(answers.size() == 2 && answers.last().first() == "再核对各自的依据。"
            && messages->property("count") == 4 && requests.isEmpty()
            && !item(window->contentItem(), "aiScopeChoices"), "ordinary answer requested bookmarks or lost history");
    screenshot("ai-chat");
    auto *composer = visibleItem(window, "aiComposer");
    require(qAbs(messages->mapToScene({}).x() - composer->mapToScene({}).x()) < 1
            && qAbs(messages->width() - composer->width()) < 1
            && qAbs(visibleItem(window, "aiReply")->mapToScene({}).x() - composer->mapToScene({}).x()) < 1
            && composer->mapToScene({}).y() - messages->mapToScene({0, messages->height()}).y() >= 16,
            "reply column or composer spacing misaligned");
    checkModelMenu(window, vault, screenshot);
    ask("截断回复");
    require(answers.size() == 2 && messages->property("count") == 4 && !vault.error().isEmpty()
            && prompt->property("text") == "截断回复", "partial answer accepted or question lost");
    prompt->setProperty("text", "");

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
    click(window, "nav3");
    QSignalSpy reports(&vault, &Session::aiReportReady);
    // 范围不清时直接列出本地条件，不能默认选中全库。取消保留用户正在输入的下一条消息。
    ask("整理一下我的收藏");
    auto *scopeChoices = visibleItem(window, "aiScopeChoices");
    require(messages->isAncestorOf(scopeChoices) && !visibleItem(window, "aiReadSelection")->isEnabled()
            && !item(window->contentItem(), "webToolSearch"), "unscoped question silently selected the library");
    screenshot("ai-filters");
    prompt->setProperty("text", "暂存问题");
    prompt->forceActiveFocus();
    QTest::keyClick(window, Qt::Key_Escape);
    require(!item(window->contentItem(), "aiScopeChoices") && reports.isEmpty() && prompt->property("text") == "暂存问题",
            "dismissing suggestions lost draft or started reading");

    // 找不到用户提到的主题不扩大到全库，模型夹带的其他词不能匹配。
    ask("找找收藏里的天文笔记");
    require(requests.size() == 2 && requests.last().first().toStringList() == QStringList{"天文笔记"}
            && !visibleItem(window, "aiReadSelection")->isEnabled(), "unmatched topic expanded to unrelated bookmarks");
    ask("对比我收藏的观测资料，盐度变化的原因有什么不同？");
    require(requests.size() == 3 && answers.size() == 2 && reports.isEmpty(), "suggestions started reading");
    auto *read = visibleItem(window, "aiReadSelection");
    require(visibleItem(window, "aiFilter-topic-0")->property("text") == "观测资料 · 2 篇"
            && read->property("text") == "阅读 2 篇", "question keyword did not select matching descendants");
    screenshot("ai-scope");
    // 各个条件只切换本地候选。全部、关键词、目录分别按条目身份计数，不按网址去重。
    click(window, "aiFilter-all-2");
    require(visibleItem(window, "aiScopeChoices")->property("count").toInt() == vault.bookmarkPages(true).size(),
            "all filter missed bookmarks");
    click(window, "aiCustomFilter");
    auto *keyword = visibleItem(window, "aiKeyword");
    keyword->setProperty("text", "旅行手记");
    require(read->property("text") == "阅读 1 篇", "custom filter missed a title");
    keyword->setProperty("text", "127.0.0.1");
    require(visibleItem(window, "aiScopeChoices")->property("count").toInt() >= 4, "website filter missed articles");
    keyword->setProperty("text", "没有这个主题");
    require(!read->isEnabled(), "empty match enabled reading");
    click(window, "aiBackToFilters");
    checkFormRow(window, {"nav3"});
    click(window, "aiFilter-folder-1");
    require(read->property("text") == "阅读 3 篇" && reports.isEmpty() && !vault.busy(),
            "folder selection missed descendants or started reading");
    const auto normal = window->size();
    window->resize(window->minimumSize());
    checkFormRow(window, {"nav3"});
    screenshot("ai-scope-small");
    require(messages->contains(read->mapToItem(messages, read->boundingRect().center()))
            && qAbs(visibleItem(window, "aiScopeChoices")->mapToItem(messages, QPointF{}).x()) < 1,
            "narrow window clipped or indented confirmation");
    // 点击阅读后沿用原问题，只有选定的范围参与回答。
    click(window, "aiReadSelection");
    waitFor([&] { return !item(window->contentItem(), "aiScopeChoices"); }, "selection stayed open");
    waitFor([&] { return !vault.busy(); }, "AI reading did not finish");
    require(reports.count() == 1, "AI report missing");
    require(answers.size() == 3 && answers.last().first().toString().contains("暴雨排水") && requests.size() == 3,
            "reading context missing from chat answer");
    screenshot("ai-answer-small");
    window->resize(normal);
    screenshot("ai-answer");
    click(window, "aiShowReport");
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
    waitFor([&] { return !item(window->contentItem(), "aiApply"); }, "AI dialog stayed open");
    require(!item(window->contentItem(), "aiShowReport"), "applied moves can be submitted twice");
    ask("能直接比较吗？");
    require(answers.size() == 4 && requests.size() == 3 && !item(window->contentItem(), "aiScopeChoices"),
            "follow-up did not reuse the reading");
    // 带有模型指定网址的伪请求只能按普通文本显示。
    ask("演示请求边界");
    require(answers.size() == 5 && requests.size() == 3 && reports.size() == 1
            && !item(window->contentItem(), "aiScopeChoices"), "untrusted request triggered a selection");
    exerciseModelSwitch(window, vault, base);
    click(window, "nav2");
}
}
