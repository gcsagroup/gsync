// Qt 列表只接收摘要。密码仅在读取选中条目时交付，保存沿用进入编辑时的修订号。
#include "session.hpp"
#include <QJsonDocument>
#include "login_actions.hpp"
#include "bookmark_web.hpp"
#include "bookmark_roots.hpp"
#include <QFileInfo>
#include <QDir>
#include <QUuid>
#include <QSet>

namespace {
QString q(const std::string &s) { return QString::fromStdString(s); }
QVariantMap summary(const pb::Entry &e) {
    // 内置目录按稳定身份识别，同名的用户文件夹仍允许移动或删除。
    const auto *root = pb::bookmarkRoot(e.id);
    return {{"rootRole", root ? QString::fromLatin1(root->role) : QString{}},
            {"id", q(e.id)},
            {"kind", q(e.kind)},
            {"title", q(e.title)},
            {"parent", q(e.parent)},
            {"url", q(e.url)},
            {"username", q(e.username)},
            {"editable", e.editable()}};
}
// 普通保存和带附件的后台保存使用同一映射，保留进入编辑时的身份与修订。
void readDraft(const QVariantMap &draft, pb::Entry &e) {
    auto val = [&](const char *name) { return draft.value(name).toString().toStdString(); };
    e.kind = val("kind");
    e.id = val("id");
    e.parent = val("parent");
    e.revision = val("revision");
    e.title = val("title");
    e.url = val("url");
    e.username = val("username");
    e.password = val("password");
    e.notes = val("notes");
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
        std::vector<pb::Vault::AttachmentInfo> files;
        auto e = view(bookmarks)->detail(id.toStdString(), bookmarks ? nullptr : &files);
        pb::ui::WipeBuffer wipe{e.password};
        auto result = summary(e);
        if (bookmarks && e.analysis.is_object())
            result.insert("analysis", QJsonDocument::fromJson(QByteArray::fromStdString(e.analysis.dump())).toVariant());
        if (!bookmarks) {
            QVariantList attachments;
            for (const auto &file : files)
                attachments.push_back(QVariantMap{{"id", q(file.id)}, {"name", q(file.name)}});
            result.insert("attachments", attachments);
        }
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
        pb::Entry e;
        pb::ui::WipeBuffer wipe{e.password};
        readDraft(draft, e);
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
void Session::placeBookmark(QString item, QString oldParent, QString folder, QString anchor, bool after) {
    if (!opened() || busy())
        return;
    run([this, books = books_, item, oldParent, folder, anchor, after]() -> Done {
        try {
            books->placeBookmark(item.toStdString(), oldParent.toStdString(), folder.toStdString(), anchor.toStdString(), after);
        } catch (const pb::UnconfirmedCommit &pending) {
            if (!books->confirmed(pending))
                throw;
        }
        return [this] { Q_EMIT contentsChanged(); };
    });
}
void Session::saveAttachments(QString id, QString revision, QVariantList changes, QVariantMap draft) {
    if (!logins_ || busy() || changes.isEmpty())
        return;
    auto logins = logins_;
    run([=, this]() -> Done {
        std::vector<pb::AttachmentChange> files;
        for (const auto &value : changes) {
            const auto file = value.toMap();
            files.push_back({file.value("id").toString().toStdString(), file.value("source").toString().toStdWString()});
        }
        QString savedId = id;
        try {
            if (draft.isEmpty())
                logins->changeAttachments(id.toStdString(), revision.toStdString(), files);
            else {
                pb::Entry entry;
                pb::ui::WipeBuffer wipe{entry.password};
                readDraft(draft, entry);
                savedId = q(logins->save(entry, files));
            }
        } catch (const pb::UnconfirmedCommit &pending) {
            // 编辑器沿用核对保存流程。独立附件操作重新读取最新修订，避免误报成功。
            if (!draft.isEmpty()) {
                return [this, pending] {
                    pending_ = pending;
                    fail(QString::fromUtf8(pending.what()));
                };
            }
            if (!logins->confirmed(pending))
                return [this, pending] {
                    Q_EMIT contentsChanged();
                    fail(QString::fromUtf8(pending.what()));
                };
        } catch (const std::exception &error) {
            if (!draft.isEmpty())
                throw;
            // 独立操作失败后重读清单，避免下一次仍对着过期行重试。
            return [this, message = QString::fromUtf8(error.what())] {
                Q_EMIT contentsChanged();
                fail(message);
            };
        }
        return [this, savedId, editing = !draft.isEmpty()] {
            Q_EMIT contentsChanged();
            if (editing)
                Q_EMIT loginDraftSaved(savedId);
        };
    });
}
// 保存对话框关闭后仍可能发生同步，实际读取时再次核对修订。
void Session::exportAttachment(QString id, QString revision, QString part, QString file) {
    if (!logins_ || file.isEmpty() || revision.isEmpty())
        return;
    auto logins = logins_;
    run([=]() -> Done {
        auto data = logins->attachment(id.toStdString(), part.toStdString(), revision.toStdString());
        pb::ui::WipeBuffer wipe{data};
        pb::writeAtomic(pb::Path(file.toStdWString()), data);
        return [] {};
    });
}
QVariantList Session::bookmarkPages(bool byEntry) {
    QVariantList result;
    if (books_)
        try {
            // 检测和导出按网址去重；助手按收藏身份筛选，同一网址的不同收藏独立计数。
            std::vector<pb::Entry> entries;
            const auto pages = books_->bookmarkURLs(byEntry ? &entries : nullptr);
            if (byEntry) {
                for (const auto &entry : entries) {
                    if (entry.kind != "bookmark" || entry.urls.empty()) continue;
                    auto row = summary(entry);
                    QStringList urls;
                    for (const auto &address : entry.urls) urls << q(address);
                    row.insert("urls", urls);
                    row.insert("revision", q(entry.revision));
                    row.insert("cached", pb::reusableBookmarkAnalysis(entry));
                    result.push_back(row);
                }
                return result;
            }
            QSet<QString> seen;
            for (const auto &page : pages) {
                const auto url = q(page.url);
                if (!url.isEmpty() && !seen.contains(url)) {
                    seen.insert(url);
                    result.push_back(QVariantMap{{"url", url}, {"title", q(page.title)}});
                }
            }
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
        if (pages.empty() || !selected.isEmpty())
            throw pb::Fault("所选网址已变化，请重新选择");
        pb::Path output;
        if (format != "check") {
            // 每批使用独占子目录，防止导出时覆盖用户已有文件或资源。
            output = pb::Path(folder.toStdWString()) /
                     (L"Gsync-" + QUuid::createUuid().toString(QUuid::WithoutBraces).left(12).toStdWString());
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
        QVariantList report;
        for (size_t i = 0; i < results.size(); ++i) {
            const auto &result = results[i];
            QStringList issues;
            for (const auto &issue : result.issues)
                issues << QString::fromStdWString(issue.name + L" · " + issue.url + L" · " + issue.reason);
            report.push_back(QVariantMap{{"title", q(pages[i].title)}, {"url", q(pages[i].url)},
                                         {"status", result.status.empty() ? tr("已取消") : QString::fromStdWString(result.status)},
                                         {"succeeded", result.succeeded}, {"issues", issues}});
        }
        return [this, report, directory = QDir::toNativeSeparators(QString::fromStdWString(output.wstring())),
                cancelled = cancelled_.load()] {
            Q_EMIT webTaskFinished(report, directory, cancelled);
        };
    });
}
