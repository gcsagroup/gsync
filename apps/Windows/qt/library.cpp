// Qt 列表只接收摘要。密码仅在读取选中条目时交付，保存沿用进入编辑时的修订号。
#include "session.hpp"
#include "login_actions.hpp"
#include "bookmark_web.hpp"
#include <QFileInfo>
#include <QUuid>
#include <QSet>

namespace {
QString q(const std::string &s) { return QString::fromStdString(s); }
QVariantMap summary(const pb::Entry &e) {
    return {{"id", q(e.id)},   {"kind", q(e.kind)},         {"title", q(e.title)},     {"parent", q(e.parent)},
            {"url", q(e.url)}, {"username", q(e.username)}, {"editable", e.editable()}};
}
} // namespace
QVariantList Session::entries(bool bookmarks, bool trash, const QString &parent, const QString &query) {
    QVariantList result;
    if (!opened())
        return result;
    try {
        auto v = view(bookmarks);
        for (const auto &e : v->entries(trash)) {
            if (bookmarks && !trash && query.isEmpty() && q(e.parent) != parent)
                continue;
            if (!query.isEmpty() && !q(e.title).contains(query, Qt::CaseInsensitive) &&
                !q(e.username).contains(query, Qt::CaseInsensitive) &&
                !q(e.url).contains(query, Qt::CaseInsensitive))
                continue;
            result.push_back(summary(e));
        }
    } catch (const std::exception &e) {
        fail(QString::fromUtf8(e.what()));
    }
    return result;
}
QVariantMap Session::directory(const QString &folder, const QVariantMap &cursor) {
    if (!books_)
        return {};
    try {
        auto store = books_->storage();
        const auto version = QString::number(store->generation());
        const bool append = cursor.value("version") == version && cursor.value("folder") == folder;
        pb::PageAfter after;
        if (append) {
            after.order = cursor.value("order").toString().toLongLong();
            after.id = cursor.value("id").toString().toStdString();
        }
        auto page = books_->directory(folder.toStdString(), after, 65);
        if (QString::number(store->generation()) != version)
            throw pb::Fault("读取期间保险库已变化，请刷新目录");
        QVariantMap next;
        if (page.size() > 64) {
            page.pop_back();
            const auto &last = page.back();
            next = {{"version", version},
                    {"folder", folder},
                    {"id", q(last.id)},
                    {"order", QString::number(last.order)}};
        }
        QVariantList rows;
        for (const auto &e : page)
            rows.push_back(summary(e));
        return {{"rows", rows}, {"next", next}, {"append", append}};
    } catch (const std::exception &e) {
        fail(QString::fromUtf8(e.what()));
        return {};
    }
}
QVariantList Session::folders() {
    QVariantList result;
    if (opened())
        try {
            for (const auto &e : books_->folders())
                result.push_back(summary(e));
        } catch (const std::exception &e) {
            fail(QString::fromUtf8(e.what()));
        }
    return result;
}
QVariantMap Session::detail(bool bookmarks, const QString &id) {
    if (!opened() || id.isEmpty())
        return {};
    try {
        auto e = view(bookmarks)->detail(id.toStdString());
        pb::ui::WipeBuffer wipe{e.password};
        auto result = summary(e);
        result.insert("revision", q(e.revision));
        result.insert("password", q(e.password));
        result.insert("notes", q(e.notes));
        return result;
    } catch (const std::exception &e) {
        fail(QString::fromUtf8(e.what()));
        return {};
    }
}
void Session::discardDraft() {
    if (pending_) {
        pending_.reset();
        Q_EMIT changed();
    }
}
bool Session::save(const QVariantMap &draft) {
    if (!opened() || busy())
        return false;
    try {
        auto val = [&](const char *name) { return draft.value(name).toString().toStdString(); };
        pb::Entry e;
        pb::ui::WipeBuffer wipe{e.password};
        e.kind = val("kind");
        e.id = val("id");
        e.parent = val("parent");
        e.revision = val("revision");
        e.title = val("title");
        e.url = val("url");
        e.username = val("username");
        e.password = val("password");
        e.notes = val("notes");
        auto v = view(e.kind != "login");
        if (pending_) {
            if (!v->confirmed(*pending_))
                throw pb::Fault("保存结果仍待确认");
            discardDraft();
        } else
            v->save(e);
        clearError();
        Q_EMIT contentsChanged();
        return true;
    } catch (const pb::UnconfirmedCommit &e) {
        pending_ = e;
        fail(QString::fromUtf8(e.what()));
    } catch (const std::exception &e) {
        fail(QString::fromUtf8(e.what()));
    }
    return false;
}
void Session::itemAction(bool bookmarks, const QString &id, const QString &action) {
    if (!opened() || busy() || id.isEmpty())
        return;
    try {
        auto v = view(bookmarks);
        auto key = id.toStdString();
        if (action == "remove")
            v->remove(key);
        else if (action == "recover")
            v->recover(key);
        else if (action == "up" || action == "down")
            v->move(key, action == "up" ? -1 : 1);
        else
            return;
        clearError();
        Q_EMIT contentsChanged();
    } catch (const std::exception &e) {
        fail(QString::fromUtf8(e.what()));
    }
}
QVariantList Session::attachments(bool bookmarks, const QString &id) {
    QVariantList result;
    if (opened())
        try {
            for (const auto &part : view(bookmarks)->attachments(id.toStdString()))
                result.push_back(QVariantMap{{"name", q(part.at("name").get<std::string>())},
                                             {"id", q(part.at("id").get<std::string>())}});
        } catch (const std::exception &e) {
            fail(QString::fromUtf8(e.what()));
        }
    return result;
}
void Session::attachment(bool bookmarks, const QString &id, const QString &part, const QString &file, bool add) {
    if (!opened() || file.isEmpty())
        return;
    auto v = view(bookmarks);
    run([=, this] {
        pb::Path path(file.toStdWString());
        if (add) {
            if (std::filesystem::file_size(path) > 10 * 1024 * 1024)
                throw pb::Fault("单个附件不能超过 10 MiB");
            v->attach(id.toStdString(), part.toStdString(), pb::utf8(path.filename().wstring()),
                      pb::readFile(path));
        } else
            pb::writeAtomic(path, v->attachment(id.toStdString(), part.toStdString()));
        return [this] {
            Q_EMIT contentsChanged();
            Q_EMIT notice(tr("附件已保存"));
        };
    });
}
QVariantList Session::bookmarkPages() {
    QVariantList result;
    if (books_)
        try {
            for (const auto &page : books_->bookmarkURLs())
                result.push_back(QVariantMap{{"url", q(page.url)}, {"title", q(page.title)}});
        } catch (const std::exception &e) {
            fail(QString::fromUtf8(e.what()));
        }
    return result;
}
void Session::cancelExport() {
    if (exportProgress_ >= 0)
        cancelled_ = true;
}
void Session::exportBookmarks(const QString &folder, const QString &format, const QStringList &urls) {
    if (!books_ || busy_)
        return;
    if (!QStringList{"check", "html", "md", "pdf"}.contains(format) || urls.isEmpty() ||
        (format != "check" && folder.isEmpty())) {
        fail(tr("请选择网址和导出位置"));
        return;
    }
    auto books = books_;
    const auto epoch = generation_;
    exportProgress_ = 0;
    run([=, this] {
        QSet<QString> selected(urls.begin(), urls.end());
        std::vector<pb::BookmarkURL> pages;
        for (const auto &page : books->bookmarkURLs())
            if (selected.remove(q(page.url)))
                pages.push_back(page);
        if (pages.empty())
            throw pb::Fault("所选网址已不存在");
        pb::Path output;
        if (format != "check") {
            // 每批使用独占子目录，防止导出时覆盖用户已有文件或资源。
            output = pb::Path(folder.toStdWString()) /
                     (L"PB Sync-" + QUuid::createUuid().toString(QUuid::WithoutBraces).left(12).toStdWString());
            if (!std::filesystem::create_directory(output))
                throw pb::Fault("无法创建导出目录");
        }
        auto results = pb::processPages(pages, format.toStdString(), output, cancelled_, [this, epoch] {
            QMetaObject::invokeMethod(
                this,
                [this, epoch] {
                    if (generation_ == epoch && exportProgress_ >= 0) {
                        ++exportProgress_;
                        Q_EMIT changed();
                    }
                },
                Qt::QueuedConnection);
        });
        QStringList report;
        if (!output.empty())
            report << QString::fromStdWString(output.wstring());
        for (size_t i = 0; i < results.size(); ++i) {
            report << q(pages[i].title) + " · " + q(pages[i].url);
            report << (results[i].status.empty() ? tr("已取消") : QString::fromStdWString(results[i].status));
            for (const auto &issue : results[i].issues)
                report << QString::fromStdWString(issue.name + L" · " + issue.url + L" · " + issue.reason);
        }
        return [this, report] { Q_EMIT notice(report.join('\n')); };
    });
}
