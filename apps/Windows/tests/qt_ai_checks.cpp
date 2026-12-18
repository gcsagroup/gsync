// 用临时保险库和回环模型验证导航、对话、模型切换、目录范围、摘要回读及显式分类。
#include "qt_dialog_checks.hpp"
#include "qt_ui_checks.hpp"
#include "session.hpp"
#include <QQmlContext>
#include <QQmlExpression>
#include <QSignalSpy>

namespace qtCheck {
namespace {
// 下拉框挂在独立的窗口遮罩上。等设置页完成缩放，再按最终控件坐标触发候选列表。
void openModelSettings(QQuickWindow *window) {
    click(window, "configureAI");
    waitFor([&] {
        auto *dialog = window->findChild<QObject *>("aiSettingsDialog");
        return dialog && dialog->property("opened").toBool();
    }, "model settings did not open");
}

// 普通协议只列出网址，直接键入未匹配的自建地址时保留输入，不需要“自定义”占位行。
void checkAddressSuggestions(QQuickWindow *window, const std::function<void(const QString &)> &screenshot) {
    auto *endpoint = visibleItem(window, "aiEndpoint");
    click(window, "aiEndpoint");
    auto *popup = endpoint->findChild<QObject *>("aiAddressChoices");
    auto *list = checkChoicePopup(endpoint, popup);
    require(list->property("count") == 1 && visibleItem(window, "aiAddress-default")->property("text")
                == "https://api.openai.com/v1/chat/completions", "address menu contains extra titles or rows");
    screenshot("ai-openai-address");
    QTest::keyClick(window, Qt::Key_A, Qt::ControlModifier);
    QTest::keyClick(window, Qt::Key_X);
    require(!popup->property("visible").toBool() && endpoint->property("text") == "x" && endpoint->hasActiveFocus(),
            "typing a custom endpoint lost input or left a blank suggestion");
}

// 协议切换须清掉其他服务的密钥。点击模型框才拉取列表，过滤、清空和零匹配都不发新请求。
void checkOllamaPreset(QQuickWindow *window, Session &vault, const QString &base,
                       const std::function<void(const QString &)> &screenshot) {
    auto *prompt = visibleItem(window, "aiPrompt");
    prompt->setProperty("text", "这是未发送的草稿");
    auto *provider = visibleItem(window, "aiProvider");
    auto *key = visibleItem(window, "aiKey");
    auto *endpoint = visibleItem(window, "aiEndpoint");
    auto *model = visibleItem(window, "aiModel");
    key->setProperty("text", "unsaved-other-key");
    QSignalSpy listings(&vault, &Session::aiModelsLoaded);
    click(window, "aiProvider");
    checkChoicePopup(provider, provider->property("popup").value<QObject *>());
    screenshot("ai-protocols");
    click(window, "aiProvider-option-4");
    require(provider->property("currentText") == "Ollama" && endpoint->property("text") == "http://127.0.0.1:11434"
            && key->property("text").toString().isEmpty() && listings.isEmpty() && !vault.busy(),
            "Ollama inherited another protocol's key or queried without clicking");
    screenshot("ai-ollama");
    click(window, "aiEndpoint");
    auto *addresses = endpoint->findChild<QObject *>("aiAddressChoices");
    auto *addressList = checkChoicePopup(endpoint, addresses);
    require(addressList->property("count") == 2
            && visibleItem(window, "aiAddress-default")->property("text") == "http://127.0.0.1:11434"
            && visibleItem(window, "aiAddress-remote")->property("text") == "https://ollama.com/api",
            "Ollama must offer only the local and official cloud URLs initially");
    screenshot("ai-ollama-address");
    // 只验证官方预设和凭据隔离，绝不向公网发送测试密钥或收藏内容。
    key->setProperty("text", "local-only");
    model->setProperty("text", "local-model");
    click(window, "aiAddress-remote");
    require(endpoint->property("text") == "https://ollama.com/api" && endpoint->hasActiveFocus()
            && key->property("text").toString().isEmpty() && model->property("text").toString().isEmpty()
            && key->property("placeholderText").toString().contains("Ollama") && listings.isEmpty(),
            "cloud preset failed to fill the official endpoint or retained local credentials");
    key->setProperty("text", "cloud-only");
    click(window, "aiEndpoint");
    click(window, "aiAddress-default");
    require(endpoint->property("text") == "http://127.0.0.1:11434" && listings.isEmpty()
            && key->property("text").toString().isEmpty(), "local address not restored or inherited cloud key");
    endpoint->setProperty("text", base);
    click(window, "aiModel");
    waitFor([&] { return !vault.busy() && listings.size() == 1; }, "Ollama list not available");
    auto *choices = model->findChild<QObject *>("aiModelChoices");
    auto *list = checkChoicePopup(model, choices);
    require(model->hasActiveFocus() && list->property("count") == 4, "dropdown search not focused");
    QTest::keyClick(window, Qt::Key_X);
    QTest::keyClick(window, Qt::Key_Return);
    require(!choices->property("selectable").toBool() && choices->property("opened").toBool()
            && model->property("text").toString().toLower() == "x", "unmatched filter chose a model");
    QTest::keyClick(window, Qt::Key_Backspace);
    QTest::keyClick(window, Qt::Key_Q, Qt::ShiftModifier);
    QTest::keyClick(window, Qt::Key_W);
    waitFor([&] { return list->property("count") == 2; }, "case insensitive filtering failed");
    screenshot("ai-model-filter");
    click(window, "aiModelChoice-qwen3:8b");
    require(model->property("text") == "Qwen3 8B" && model->property("modelId") == "qwen3:8b" && listings.size() == 1,
            "formatted Ollama tag lost its ID or fetched twice");
    click(window, "aiSaveProfile");
    waitFor([&] { return !item(window->contentItem(), "aiEndpoint"); }, "Ollama profile not saved");

    // 预设点击只提交一次提问，不清空草稿，不直接读取收藏。模型必须返回原生的完整消息。
    QSignalSpy requests(&vault, &Session::aiBookmarksRequested);
    QSignalSpy reports(&vault, &Session::aiReportReady);
    click(window, "aiPreset-organize");
    waitFor([&] { return !vault.busy(); }, "preset prompt did not finish");
    require(requests.size() == 1 && reports.isEmpty() && prompt->property("text") == "这是未发送的草稿"
            && !item(window->contentItem(), "aiPreset-organize") && item(window->contentItem(), "aiScopeChoices"),
            "preset lost draft or read bookmarks without consent");
    openModelSettings(window);
    provider = visibleItem(window, "aiProvider");
    require(provider->property("currentText") == "Ollama" && visibleItem(window, "aiModel")->property("text") == "Qwen3 8B"
            && vault.aiProfile("")["model"] == "qwen3:8b",
            "saved Ollama profile missing");
    // 已保存的自建地址只能作为独立候选，不能覆盖官方云服务。
    endpoint = visibleItem(window, "aiEndpoint");
    click(window, "aiEndpoint");
    addressList = checkChoicePopup(endpoint, endpoint->findChild<QObject *>("aiAddressChoices"));
    require(addressList->property("count") == 3 && visibleItem(window, "aiAddress-saved")->property("text") == base
            && visibleItem(window, "aiAddress-remote")->property("text") == "https://ollama.com/api",
            "custom endpoint replaced the official Ollama address");
    QTest::keyClick(window, Qt::Key_Escape);
    click(window, "aiProvider");
    checkChoicePopup(provider, provider->property("popup").value<QObject *>());
    click(window, "aiProvider-option-0");
}

// 鼠标停在模型名上时只保留控件自身的高亮，原始 ID 仅在编辑时显示。
void checkModelHover(QQuickWindow *window, QQuickItem *control) {
    QTest::mouseMove(window, control->mapToScene(control->boundingRect().center()).toPoint());
    waitFor([&] { return control->property("hovered").toBool(); }, "model hover missed");
    QQmlExpression tip(qmlContext(control), control, QStringLiteral("ToolTip.visible"));
    const auto visible = tip.evaluate();
    require(!tip.hasError() && visible.isValid() && !visible.toBool(), "model ID tooltip visible on hover");
}

// 选择、编辑和筛选必须区分用户能读到的名称与模型服务接受的 ID，自定义名称保持原样。
void checkModelNames(QQuickWindow *window, QQuickItem *model, QObject *choices,
                     const std::function<void(const QString &)> &screenshot) {
    model->setProperty("text", "");
    click(window, "aiModel");
    auto *list = checkChoicePopup(model, choices);
    waitFor([&] { return !choices->property("loading").toBool(); }, "model names did not load");
    require(visibleItem(window, "aiModelChoice-gpt-6.3-astra")->property("text") == "GPT-6.3 Astra"
            && visibleItem(window, "aiModelChoice-gpt-4o-mini")->property("text") == "GPT-4o Mini"
            && visibleItem(window, "aiModelChoice-claude-sonnet-4.5")->property("text") == "Claude Sonnet 4.5"
            && visibleItem(window, "aiModelChoice-gemini-2.5-pro")->property("text") == "Gemini 2.5 Pro"
            && visibleItem(window, "aiModelChoice-grok-4")->property("text") == "Grok 4"
            && visibleItem(window, "aiModelChoice-lab/my-model:v1")->property("text") == "lab/my-model:v1",
            "unexpected model display names");
    screenshot("ai-model-names");
    QTest::keyClick(window, Qt::Key_A, Qt::ControlModifier);
    QTest::keyClick(window, Qt::Key_3);
    QTest::keyClick(window, Qt::Key_Space);
    QTest::keyClick(window, Qt::Key_A);
    waitFor([&] { return list->property("count") == 1; }, "display-name search missed spaced suffix");
    checkModelHover(window, visibleItem(window, "aiModelChoice-gpt-6.3-astra"));
    screenshot("ai-model-hover");
    click(window, "aiModelChoice-gpt-6.3-astra");
    require(model->property("text") == "GPT-6.3 Astra" && model->property("modelId") == "gpt-6.3-astra",
            "model selector replaced the ID with its display name");
    click(window, "aiModel");
    checkChoicePopup(model, choices);
    require(model->property("text") == "gpt-6.3-astra", "editable model did not restore its raw ID");
    QTest::keyClick(window, Qt::Key_Escape);
    visibleItem(window, "aiEndpoint")->forceActiveFocus();
    require(model->property("text") == "GPT-6.3 Astra", "model label did not return after editing");
}

// 三个阶段都使用同一个小圆弧，检查实际渲染尺寸、间距与文字中线，避免主题撑大控件。
void checkProgress(QQuickWindow *window, const QString &stage) {
    auto *label = visibleItem(window, "aiProgressLabel");
    auto *spinner = visibleItem(window, "aiProgressSpinner");
    waitFor([&] { return label->property("text").toString().startsWith(stage) && label->x() > 0; },
            "AI progress stage did not appear");
    const auto gap = label->x() - spinner->x() - spinner->width();
    require(spinner->width() == 16 && spinner->height() == 16 && spinner->property("status").toInt() == 1
            && gap >= 6 && gap <= 8 && qAbs(spinner->y() + 8 - label->y() - label->height() / 2) <= 1,
            "AI spinner too large or not aligned to progress label");
}

// 菜单允许遮住草稿，实际面板的左下角必须紧贴模型按钮左上角，不能随草稿增高而远离按钮。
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
    require(menu && composer->isAncestorOf(button) && button->property("text") == "GPT-6.3 Astra"
            && qAbs(button->mapToScene(button->boundingRect().center()).y()
                    - send->mapToScene(send->boundingRect().center()).y()) < 1
            && button->x() + button->width() < send->x(), "model switch misplaced in composer");
    checkModelHover(window, button);
    auto openMenu = [&] {
        click(window, "aiModelSwitch");
        waitFor([&] { return !menu->property("loading").toBool() && menu->property("opened").toBool(); },
                "model menu did not open");
        auto *panel = menu->property("background").value<QQuickItem *>();
        require(panel, "model menu background missing");
        waitFor([&] {
            const auto bounds = panel->mapRectToScene(panel->boundingRect());
            const auto anchor = button->mapToScene({});
            const auto gap = anchor.y() - bounds.bottom();
            return bounds.top() >= 0 && qAbs(bounds.left() - anchor.x()) <= 1 && gap >= 0 && gap <= 6;
        }, "model menu not directly above the button");
    };
    openMenu();
    auto *current = visibleItem(window, "aiModelChoice-gpt-6.3-astra");
    require(current->property("text") == button->property("text") && item(current, "choiceCheck"),
            "current model not marked");
    checkModelHover(window, current);
    screenshot("ai-model-switch");
    visibleItem(window, "aiModelSearch")->setProperty("text", "gpt-6.3-astra");
    require(menu->property("contentItem").value<QQuickItem *>()->property("count") == 1,
            "raw ID search failed in composer");
    QTest::keyClick(window, Qt::Key_Escape);
    require(!menu->property("visible").toBool() && vault.aiProfile("")["model"] == "gpt-6.3-astra"
            && prompt->property("text") == draft, "dismissing menu changed model or draft");

    // 窄窗下用单行草稿重新打开已缓存的列表，仍按按钮定位。
    const auto normal = window->size();
    window->resize(window->minimumSize());
    prompt->setProperty("text", "单行草稿");
    waitFor([&] { return window->size() == window->minimumSize() && composer->height() == shortHeight; },
            "compact composer did not settle");
    openMenu();
    screenshot("ai-model-switch-small");
    QTest::keyClick(window, Qt::Key_Escape);
    require(prompt->property("text") == "单行草稿", "compact model menu lost the draft");
    window->resize(normal);
}

// 验证实际消息委托的文字和位置，避免只核对后端报告而漏掉聊天另生成的方案。
QQuickItem *lastMessage(QQuickItem *messages) {
    QQuickItem *message = nullptr;
    waitFor([&] {
        const int index = messages->property("count").toInt() - 1;
        return QMetaObject::invokeMethod(messages, "itemAtIndex", Q_RETURN_ARG(QQuickItem *, message),
                                         Q_ARG(int, index)) && message && message->height() > 0;
    }, "latest chat message missing");
    return message;
}

// 本例的短答复应完整露出。窄窗中换行、展开明细时也须按阅读记录、正文、核对入口排列。
bool reviewFollowsAnswer(QQuickItem *messages, QQuickItem *message) {
    auto *answer = item(message, "aiReply");
    auto *review = item(message, "aiShowReport");
    return answer && review && answer->height() > 0 && review->height() > 0
            && answer->mapToItem(review, QPointF(0, answer->height())).y() < 0
            && review->mapToItem(messages, QPointF(0, review->height())).y() <= messages->height() + 1;
}

// 旧记录与本次记录共存。只点击指定消息自己的折叠按钮，确认明细没有挤到回复后面。
void toggleActivity(QQuickWindow *window, QQuickItem *messages, QQuickItem *message, bool expand) {
    auto *toggle = item(message, "aiActivityToggle");
    require(toggle && toggle->property("checked").toBool() != expand && toggle->height() <= 28,
            "missing or oversized activity disclosure, or wrong initial state");
    const auto center = toggle->boundingRect().center();
    waitFor([&] { return messages->contains(toggle->mapToItem(messages, center)); }, "activity outside viewport");
    QTest::mouseClick(window, Qt::LeftButton, {}, toggle->mapToScene(center).toPoint());
    waitFor([&] {
        auto *details = item(message, "aiActivityDetails");
        if (toggle->property("checked").toBool() != expand || bool(details) != expand) return false;
        auto *answer = item(message, "aiReply");
        auto *last = expand ? details : toggle;
        if (last->height() <= 0) return false;
        const QPointF bottom(0, last->height());
        if (!answer) return last->mapToItem(messages, bottom).y() <= messages->height() + 1;
        return last->mapToItem(answer, bottom).y() <= 0 && reviewFollowsAnswer(messages, message);
    }, "activity details covered the answer or failed to toggle");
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
    require(menu && listings.isEmpty() && profile["model"] == "qa-a" && profile["endpoint"] == base + "/openai/v1?case=display"
            && profile["key"] == "fixture-provider-token" && button->property("text") == "qa-a"
            && prompt->property("text") == draft && messages->property("count") == before,
            "quick switch lost chat, draft, settings or cached models");
    QSignalSpy replies(&vault, &Session::aiAnswered);
    QTest::keyClick(window, Qt::Key_Return);
    waitFor([&] { return !vault.busy(); }, "switched model did not finish");
    require(replies.size() == 1 && replies.first().first() == "新模型已收到问题。", "model switch leaked prior context");

    // 换地址后旧列表失效。新服务不支持列出模型时仍保留手填的名称和草稿，允许重新设置。
    openModelSettings(window);
    visibleItem(window, "aiEndpoint")->setProperty("text", base + "/v1?case=empty");
    click(window, "aiSaveProfile");
    waitFor([&] { return !item(window->contentItem(), "aiEndpoint"); }, "new service not saved");
    prompt->setProperty("text", draft);
    click(window, "aiModelSwitch");
    waitFor([&] { return listings.size() == 1 && !menu->property("loading").toBool(); }, "failed model list stayed busy");
    require(!menu->property("loadError").toString().isEmpty() && vault.error().isEmpty() && vault.aiProfile("")["model"] == "qa-a"
            && prompt->property("text") == draft && button->isEnabled(), "empty model list discarded selection or draft");
    QTest::keyClick(window, Qt::Key_Escape);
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
            // 同步页两种状态都用矢量云图标，其他页未选中时仍使用系统线框字形。
            if (i == 2) {
                const auto icon = tab == name ? "qrc:/icons/nav-sync-filled.svg" : "qrc:/icons/nav-sync.svg";
                require(art && art->property("source").toUrl() == QUrl(icon) && art->property("status").toInt() == 1,
                        "sync cloud icon did not follow navigation");
                continue;
            }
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
    openModelSettings(window);
    checkAddressSuggestions(window, screenshot);
    checkOllamaPreset(window, vault, base, screenshot);
    visibleItem(window, "aiEndpoint")->setProperty("text", base + "/openai/v1");
    visibleItem(window, "aiKey")->setProperty("text", "fixture-provider-token");
    auto *model = visibleItem(window, "aiModel");
    checkFormRow(window, {"aiModel"});
    require(qAbs(model->width() - visibleItem(window, "aiProvider")->width()) < 1
            && !item(window->contentItem(), "aiFetchModels"), "model field does not fill form");
    QSignalSpy models(&vault, &Session::aiModelsLoaded);
    // 慢请求不能灰掉后方导航或表单。点外部空白两次应先撤销请求，再保持设置窗口和未保存的字段。
    auto *choices = model->findChild<QObject *>("aiModelChoices");
    visibleItem(window, "aiEndpoint")->setProperty("text", base + "/v1?case=slow");
    click(window, "aiModel");
    checkChoicePopup(model, choices);
    require(!vault.busy() && choices->property("loading").toBool() && visibleItem(window, "nav0")->isEnabled()
            && visibleItem(window, "aiEndpoint")->isEnabled() && visibleItem(window, "aiKey")->isEnabled(),
            "refresh disabled unrelated controls");
    screenshot("ai-model-loading");
    for (int i = 0; i < 2; ++i)
        QTest::mouseClick(window, Qt::LeftButton, {}, QPoint(190, 315));
    require(!choices->property("visible").toBool() && visibleItem(window, "aiKey")->property("text") == "fixture-provider-token",
            "blank click lost model settings");
    visibleItem(window, "aiEndpoint")->setProperty("text", base + "/openai/v1");
    click(window, "aiModel");
    waitFor([&] { return !models.isEmpty(); }, "model request did not finish");
    require(models.count() == 1 && models.first().first().toStringList().contains("qa-z"), "model list missing");
    checkChoicePopup(model, choices);
    screenshot("ai-model-list");
    click(window, "aiModelChoice-qa-z");
    waitFor([&] { return !choices->property("visible").toBool(); }, "model row click did not dismiss list");
    require(model->property("text") == "qa-z", "model row click did not fill the editable field");
    // 长列表在靠近窗口下沿时朝上展开。末尾的已选模型应滚入视口，键盘确认不提交设置。
    visibleItem(window, "aiEndpoint")->setProperty("text", base + "/openai/v1?case=long");
    click(window, "aiModel");
    waitFor([&] { return !vault.busy() && models.size() == 2; }, "model list did not refresh");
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
            && model->hasActiveFocus(), qPrintable(QString("model keyboard selection: visible=%1 focused=%2 correct=%3 index=%4")
                .arg(choices->property("visible").toBool()).arg(model->hasActiveFocus())
                .arg(model->property("text") == "qa-z").arg(longList->property("currentIndex").toInt())));
    visibleItem(window, "aiEndpoint")->setProperty("text", base + "/openai/v1?case=display");
    checkModelNames(window, model, choices, screenshot);
    screenshot("ai-settings");
    click(window, "aiSaveProfile");
    waitFor([&] { return !item(window->contentItem(), "aiEndpoint"); }, "model settings did not save");
    require(vault.aiProfile("")["model"] == "gpt-6.3-astra", "model display name leaked into saved profile");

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
    prompt->setProperty("text", "给我一个阅读建议");
    click(window, "aiSend");
    checkProgress(window, "正在思考");
    screenshot("ai-thinking");
    waitFor([&] { return !vault.busy(); }, "first chat did not finish");
    require(!item(window->contentItem(), "aiProgressSpinner"), "spinner remained after reply");
    const auto priorTurns = 2; // Ollama 的问题和邀请仍在当前对话内，新服务却不能收到它们。
    require(answers.size() == 1 && messages->property("count") == priorTurns + 2, "first chat answer missing");
    click(window, "nav0");
    click(window, "nav3");
    ask("然后呢");
    require(answers.size() == 2 && answers.last().first() == "再核对各自的依据。"
            && messages->property("count") == priorTurns + 4 && requests.isEmpty()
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
    require(answers.size() == 2 && messages->property("count") == priorTurns + 4 && !vault.error().isEmpty()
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
    checkProgress(window, "正在阅读收藏");
    checkProgress(window, "正在整理回答");
    // 在回答到达之前就展示阅读状态。收到回答时在同一条记录下方补正文。
    auto *reading = lastMessage(messages);
    const int countBeforeAnswer = messages->property("count").toInt();
    require(reading->property("heading") == "已读 2 篇 · 1 篇待补读" && !item(reading, "aiReply")
            && !item(reading, "aiActivityDetails") && !item(reading, "aiShowReport"),
            "expected only the collapsed reading log before model answer");
    waitFor([&] { return !vault.busy(); }, "AI reading did not finish");
    require(reports.count() == 1, "AI report missing");
    require(answers.size() == 3 && answers.last().first().toString().contains("暴雨排水") && requests.size() == 3,
            "reading context missing from chat answer");
    require(messages->property("count") == countBeforeAnswer && lastMessage(messages) == reading,
            "answer separated from reading log");
    waitFor([&] { return reviewFollowsAnswer(messages, reading); }, "review action did not follow the full answer");
    screenshot("ai-answer-small");
    window->resize(normal);
    screenshot("ai-answer");
    toggleActivity(window, messages, reading, true);
    require(item(reading, "aiActivityDetails")->property("text") == "已读　旅行手记\n已读　站点对照\n待补读　缺页资料",
            "reading details lost source order or state");
    screenshot("ai-reading-expanded");
    toggleActivity(window, messages, reading, false);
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
    // 部分应用只回执实际确认的条目，其他已读和待补读的收藏均不得算入。
    auto *applied = lastMessage(messages);
    require(applied->property("heading") == "已应用分类 · 1 篇" && !item(applied, "aiActivityDetails")
            && !item(applied, "aiReply") && messages->property("count") == countBeforeAnswer + 1,
            "applied result did not append a separate collapsed activity");
    screenshot("ai-applied");
    toggleActivity(window, messages, applied, true);
    const auto receipt = item(applied, "aiActivityDetails")->property("text").toString();
    require(receipt.contains("1. 旅行手记  →  ")
            && receipt.contains(vault.detail(true, vault.detail(true, first)["parent"].toString())["title"].toString())
            && !receipt.contains("站点对照") && !receipt.contains("缺页资料"), "wrong partial classification receipt");
    screenshot("ai-applied-expanded");
    toggleActivity(window, messages, applied, false);
    ask("能直接比较吗？");
    require(answers.size() == 4 && requests.size() == 3 && !item(window->contentItem(), "aiScopeChoices"),
            "follow-up did not reuse the reading");
    // 带有模型指定网址的伪请求只能按普通文本显示。
    ask("演示请求边界");
    require(answers.size() == 5 && requests.size() == 3 && reports.size() == 1
            && !item(window->contentItem(), "aiScopeChoices"), "untrusted request triggered a selection");

    // 再次选择相同文章时默认复用。更换范围必须重置重读选项，不能把主动刷新扩展到全部收藏。
    const auto saved = vault.detail(true, second);
    ask("再读站点对照");
    auto *refresh = visibleItem(window, "aiRefreshCached");
    // 筛选区由对话页脚异步加载，等列表滚到最新一条后再通过真实鼠标点击。
    waitFor([&] { return refresh->width() > 0 && refresh->height() > 0 &&
                         messages->contains(refresh->mapToItem(messages, refresh->boundingRect().center())); },
            "cached selection clipped below chat");
    screenshot("ai-cache");
    require(!refresh->property("checked").toBool() && refresh->property("text").toString().contains("1 篇"),
            "cached selection was not offered by default");
    click(window, "aiRefreshCached");
    require(refresh->property("checked").toBool(), "refresh checkbox not interactive");
    click(window, "aiFilter-all-2");
    require(!refresh->property("checked").toBool() && refresh->property("text").toString().contains("2 篇"),
            "refresh leaked to another scope or counted unread items");
    window->resize(window->minimumSize());
    screenshot("ai-cache-mixed");
    click(window, "aiFilter-topic-0");
    screenshot("ai-cache-hit");
    waitFor([&] { auto *button = item(window->contentItem(), "aiReadSelection");
                  return button && messages->contains(button->mapToItem(messages, button->boundingRect().center())); },
            "cached read action clipped below chat");
    click(window, "aiReadSelection");
    waitFor([&] { return !vault.busy(); }, "cached reading did not finish");
    require(reports.size() == 2 && answers.size() == 6 && vault.detail(true, second)["revision"] == saved["revision"],
            "cached reading did not answer or wrote a duplicate revision");
    const auto reused = reports.last().first().toMap()["rows"].toList();
    require(reused.size() == 1 && reused.first().toMap()["cached"].toBool() &&
            reused.first().toMap()["id"] == second, "wrong cached bookmark");
    require(lastMessage(messages)->property("details") == "已读（缓存）　站点对照",
            "cached reading log used another batch");
    window->resize(normal);

    // 手输归档问题，混合已缓存和待补读的条目。聊天只使用已核对的目标，不再请求第二套分类。
    ask("帮我把观测资料归档");
    require(requests.last().at(1).toBool() && visibleItem(window, "aiReadSelection")->property("text") == "阅读 2 篇",
            "classification intent or selection lost");
    waitFor([&] { auto *action = item(window->contentItem(), "aiReadSelection");
                  return action && messages->contains(action->mapToItem(messages, action->boundingRect().center())); },
            "classification action clipped below chat");
    click(window, "aiReadSelection");
    waitFor([&] { return !vault.busy(); }, "classification did not finish");
    const auto classified = reports.last().first().toMap()["rows"].toList();
    auto *classification = lastMessage(messages);
    waitFor([&] { return reviewFollowsAnswer(messages, classification); }, "review action missing after classification");
    const auto body = classification->property("body").toString();
    require(reports.size() == 3 && answers.size() == 6 && vault.error().isEmpty() && classified.size() == 2
            && classified.first().toMap()["id"] == second && classified.first().toMap()["cached"].toBool()
            && classified.first().toMap()["newFolder"] == "盐度" && classified.last().toMap()["id"] == incomplete
            && body.startsWith("分类建议  ·  盐度 1 篇") && body.contains("1. 站点对照  →  盐度")
            && body.contains("对照站点的观测显示") && body.endsWith("2. 缺页资料  →  待补读")
            && vault.detail(true, second)["parent"] == nested, "chat disagrees with verified classification");
    screenshot("ai-classification");
    // 比视口更长的回答必须从第一行开始，不能直接跳到最后几个段落。
    ask("按出现顺序逐条说明");
    auto *longReply = lastMessage(messages);
    require(answers.size() == 7 && longReply->property("body").toString().startsWith("第 1 条。"),
            "follow-up leaked local folder names or lost reading");
    waitFor([&] { return longReply->height() > messages->height()
                         && qAbs(longReply->mapToItem(messages, QPointF{}).y()) < 1; }, "long reply started at its end");
    screenshot("ai-long-answer");
    exerciseModelSwitch(window, vault, base);

    // 服务拒绝重读时，本次报告标为待补读，库中保留上次成功结果和修订号。
    auto failedProfile = vault.aiProfile("");
    failedProfile["model"] = "qa-redirect";
    require(vault.saveAIProfile(failedProfile), "failed to set refresh fixture");
    vault.readBookmarksAI("selection", {}, {{second, saved["revision"]}}, true);
    waitFor([&] { return !vault.busy(); }, "failed refresh did not finish");
    const auto failed = reports.last().first().toMap()["rows"].toList().first().toMap();
    require(reports.size() == 4 && !failed["cached"].toBool() && failed["analysis"].toMap()["status"] == "pending"
            && vault.detail(true, second)["revision"] == saved["revision"]
            && vault.detail(true, second)["analysis"] == saved["analysis"], "failed refresh destroyed the cached article");
    click(window, "nav2");
    // 导航和标题同时改名，原来的备份、恢复入口仍须可用。
    require(visibleItem(window, "nav2Label")->property("text") == "同步"
            && visibleItem(window, "syncHeading")->property("text") == "同步"
            && visibleItem(window, "backupVault")->isEnabled() && visibleItem(window, "restoreFileVault")->isEnabled(),
            "sync title or backup commands missing");
    screenshot("sync-cloud");
}
}
