// Qt 助手入口。对话与收藏读取各自限制输入，只有用户确认分类才能移动条目。
#include "session.hpp"
#include "bookmark_web.hpp"
#include <QJsonDocument>

namespace {
using pb::Entry;
using pb::Json;

pb::AISettings checkedProfile(pb::Vault &books, const QVariantMap &form, bool requireModel) {
    auto field = [&](const char *name) { return form.value(name).toString().toStdString(); };
    pb::AISettings profile{field("endpoint"), field("model"), field("key"), field("provider")};
    pb::validateAIKeyChange(books.loadAISettings(profile.provider), profile);
    pb::validateAISettings(profile, requireModel);
    return profile;
}

struct ReadingScope {
    std::vector<Entry> items;
    Json folderNames = Json::array();
    Json destinations = Json::array();
};

// 展示路径与传给模型的候选目录来自同一快照；重名收藏按 ID 区分，遇到循环父链即停止。
ReadingScope selectScope(const std::vector<Entry> &entries, const QString &scope, const std::string &folder,
                         const QVariantMap &revisions) {
    std::map<std::string, const Entry *> folders;
    for (const auto &entry : entries)
        if (entry.kind == "folder")
            folders.emplace(entry.id, &entry);
    if (scope != "all" && scope != "selection" && (scope != "folder" || !folders.contains(folder)))
        throw pb::Fault("请选择有效的整理范围");
    ReadingScope result;
    for (const auto &entry : entries) {
        // 与筛选计数一致，旧版留下的无网址条目没有可发送的网页。
        if (entry.kind == "bookmark" && entry.urls.empty()) continue;
        std::vector<std::string> chain;
        for (auto parent = entry.parent; folders.contains(parent); parent = folders.at(parent)->parent) {
            if (std::ranges::find(chain, parent) != chain.end())
                break;
            chain.push_back(parent);
        }
        if (entry.kind == "folder") {
            std::string path;
            for (auto it = chain.rbegin(); it != chain.rend(); ++it)
                path += folders.at(*it)->title + " / ";
            path += entry.title;
            result.folderNames.push_back({{"id", entry.id}, {"name", path}});
            result.destinations.push_back({{"id", entry.id}, {"name", path}, {"revision", entry.revision}});
        } else if (entry.kind == "bookmark" && (scope == "all" ||
                   (scope == "folder" && std::ranges::find(chain, folder) != chain.end()) ||
                   (scope == "selection" && revisions.contains(QString::fromStdString(entry.id))))) {
            // 读取前校验整个范围，避免把预览后新增或换过网址的收藏发送给模型。
            if (revisions.value(QString::fromStdString(entry.id)).toString().toStdString() != entry.revision)
                throw pb::Fault("收藏已变化，请重新打开整理预览");
            result.items.push_back(entry);
        }
    }
    if (result.items.size() != static_cast<size_t>(revisions.size()))
        throw pb::Fault("所选收藏已变化，请重新打开整理预览");
    if (result.items.empty())
        throw pb::Fault("所选范围没有收藏");
    return result;
}
}

QVariantMap Session::aiProfile(QString provider) {
    try {
        auto config = view(true)->loadAISettings(provider.toStdString());
        if (config.endpoint.empty())
            config.endpoint = pb::defaultAIEndpoint(config.provider);
        return {{"provider", QString::fromStdString(config.provider)}, {"model", QString::fromStdString(config.model)},
                {"endpoint", QString::fromStdString(config.endpoint)}, {"key", QString::fromStdString(config.key)}};
    } catch (const std::exception &e) {
        fail(QString::fromUtf8(e.what()));
        return {};
    }
}
bool Session::saveAIProfile(QVariantMap profile) {
    if (busy_) return false;
    try {
        auto books = view(true);
        books->saveAISettings(checkedProfile(*books, profile, true));
        clearError();
        return true;
    } catch (const std::exception &e) {
        fail(QString::fromUtf8(e.what()));
        return false;
    }
}
void Session::fetchAIModels(QVariantMap profile) {
    if (!books_ || busy_) return;
    run([this, books = books_, profile = std::move(profile)]() -> Done {
        QStringList names;
        try {
            const auto config = checkedProfile(*books, profile, false);
            for (const auto &name : pb::listAIModels(config, cancelled_))
                names << QString::fromStdString(name);
        } catch (const std::exception &) {
            // 关闭设置页撤销本次模型列表请求，不把旧页面的网络错误显示在下一页。
            if (cancelled_) return [] {};
            throw;
        }
        return [this, names] { if (!cancelled_) Q_EMIT aiModelsLoaded(names); };
    });
}
void Session::cancelAI() { cancelled_ = true; }

void Session::askAI(QString question, QVariantList history, QString reading, bool afterReading) {
    if (!books_ || busy_) return;
    question = question.trimmed();
    if (question.isEmpty() || question.size() > 4000) {
        fail(tr("请输入 1 至 4000 个字符的问题"));
        return;
    }
    // 只复制白名单字段，按最近消息限制请求体。对话不查询任何条目，也不落盘。
    Json messages = Json::array();
    for (const auto &message : history.last(std::min<qsizetype>(history.size(), 10))) {
        const auto fields = message.toMap();
        const auto role = fields.value("role").toString();
        if (role != "user" && role != "assistant") continue;
        messages.push_back({{"role", role.toStdString()},
                            {"text", fields.value("text").toString().left(1600).toStdString()}});
    }
    Json request{{"question", question.toStdString()}, {"history", std::move(messages)},
                 {"reading", reading.left(16000).toStdString()}};
    run([this, books = books_, request = std::move(request), afterReading]() -> Done {
        const auto answer = pb::answerAI(books->loadAISettings(), request, afterReading, cancelled_);
        // 窗口锁定由 run 的代次检查拦截，用户点取消后也不展示迟到的回复。
        return [this, answer] {
            if (cancelled_) return;
            if (const auto *text = std::get_if<std::string>(&answer)) {
                Q_EMIT aiAnswered(QString::fromStdString(*text));
                return;
            }
            QStringList keywords;
            for (const auto &word : std::get<std::vector<std::string>>(answer))
                keywords << QString::fromStdString(word);
            Q_EMIT aiBookmarksRequested(keywords);
        };
    });
}

void Session::readBookmarksAI(QString scope, QString folder, QVariantMap revisions) {
    if (!books_ || busy_) return;
    exportProgress_ = 0;
    run([this, books = books_, epoch = generation_, scope, folder, revisions] {
        std::vector<Entry> snapshot;
        books->bookmarkURLs(&snapshot);
        auto selection = selectScope(snapshot, scope, folder.toStdString(), revisions);
        auto config = books->loadAISettings();
        auto batch = pb::analyzeBookmarks(selection.items, selection.folderNames, config, cancelled_, [this, epoch] {
            QMetaObject::invokeMethod(this, [this, epoch] {
                if (generation_ == epoch && exportProgress_ >= 0) {
                    ++exportProgress_;
                    Q_EMIT changed();
                }
            }, Qt::QueuedConnection);
        });
        std::vector<pb::AIChange> summaries;
        Json rows = Json::array();
        for (const auto &row : batch.reviews) {
            if (row.analysis.is_object())
                summaries.push_back({row.item.id, row.item.revision, row.analysis});
            rows.push_back({{"id", row.item.id}, {"title", row.item.title}, {"url", row.item.url},
                            {"analysis", row.analysis}, {"destination", row.folderID}, {"newFolder", row.newFolder},
                            {"reason", row.reason}, {"error", row.error}});
        }
        // 只有整批阅读完成才保存摘要；分类预览携带这次保存后的修订，不能覆盖稍后的编辑。
        if (cancelled_) throw pb::Fault("已取消整理");
        books->applyAI(summaries);
        size_t saved = 0;
        for (auto &row : rows)
            if (row.at("analysis").is_object()) row["revision"] = summaries.at(saved++).revision;
        Json report{{"rows", std::move(rows)}, {"folders", std::move(selection.destinations)},
                    {"digest", std::move(batch.digest)}, {"digestError", std::move(batch.digestError)}};
        auto result = QJsonDocument::fromJson(QByteArray::fromStdString(report.dump())).toVariant().toMap();
        return [this, result] {
            Q_EMIT aiReportReady(result);
            Q_EMIT contentsChanged();
        };
    });
}

void Session::applyBookmarkMoves(QVariantList choices) {
    if (!books_ || busy_ || choices.isEmpty()) return;
    run([this, books = books_, choices] {
        std::vector<pb::AIChange> moves;
        for (const auto &choice : choices) {
            const auto row = choice.toMap();
            auto field = [&](const char *name) { return row.value(name).toString().toStdString(); };
            // 原文依据只从加密库回读。条目和目标目录仍按用户确认时看到的修订校验。
            auto item = books->detail(field("id"));
            const auto name = row.value("newFolder").toString().trimmed().toStdString();
            if (name.size() > 512 || (name.empty() && field("destination").empty()))
                throw pb::Fault("请选择目录或填写新目录名称");
            moves.push_back({item.id, field("revision"), std::move(item.analysis), field("destination"),
                             field("folderRevision"), name, true});
        }
        if (cancelled_) throw pb::Fault("已取消分类");
        books->applyAI(moves);
        return [this] { Q_EMIT aiMovesApplied(); Q_EMIT contentsChanged(); };
    });
}
