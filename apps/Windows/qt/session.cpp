// 管理解锁会话、最近保险库和异步任务。仅将成功打开的保险库写入本机记录。
#include "session.hpp"
#include "remote_vault.hpp"
#include "sql_vault.hpp"
#include "login_actions.hpp"
#include "recovery_view.hpp"
#include <QtConcurrent>
#include <QApplication>
#include <QDialog>
#include <QDir>
#include <QFileInfo>
#include <QStandardPaths>

// 临时密钥材料由工作任务持有，任务销毁时擦除本份字节。
namespace {
struct Secret {
    explicit Secret(const QString &text) : value(text.toStdString()) {}
    ~Secret() { SecureZeroMemory(value.data(), value.size()); }
    std::string value;
};

// 位置记录只接受有界的 UTF-8 文本。目录提示不可用时仍允许用户选择别的位置。
QString readLocation(const pb::Path &file) {
    std::error_code ec;
    if (std::filesystem::file_size(file, ec) > 131072 || ec)
        return {};
    const auto data = pb::readFile(file);
    return QString::fromUtf8(reinterpret_cast<const char *>(data.data()), data.size());
}

// 本地文件可以尚未创建。不把 WebDAV 地址、相对路径或空字符串解释成程序工作目录。
QString vaultParent(const QString &file) {
    const pb::Path path(file.toStdWString());
    if (!path.is_absolute() || !pb::SqlVault::hasFileSuffix(path))
        return {};
    return QDir::fromNativeSeparators(QString::fromStdWString(path.parent_path().native()));
}
} // namespace
Session::Session(pb::Path profile) : profile_(std::move(profile)) {
    previewPool_.setMaxThreadCount(2);
    try {
        location_ = readLocation(profile_ / L"last-location");
        // 最近记录可能来自其他版本。只展示本版可打开的本地文件或 WebDAV 地址。
        if (!location_.startsWith("https://", Qt::CaseInsensitive) && !location_.startsWith("http://", Qt::CaseInsensitive)
            && !pb::SqlVault::hasFileSuffix(location_.toStdWString()))
            location_.clear();
    } catch (const std::exception &e) {
        error_ = QString::fromUtf8(e.what());
    }
    connect(&watcher_, &QFutureWatcher<Done>::finished, this, [this] {
        busy_ = false;
        exportProgress_ = -1;
        auto deliver = watcher_.future().takeResult();
        if (taskGeneration_ == generation_) {
            try {
                deliver();
            } catch (const std::exception &e) {
                fail(QString::fromUtf8(e.what()));
            }
        }
        Q_EMIT changed();
    });
}
QString Session::vaultPickerDirectory(const QString &selectedFile) const {
    const auto selected = vaultParent(selectedFile);
    if (!selected.isEmpty() && QDir(selected).exists())
        return selected;
    const auto recent = vaultParent(location_);
    if (!recent.isEmpty() && recent != selected && QDir(recent).exists())
        return recent;
    if (recent.isEmpty()) {
        try {
            const auto saved = readLocation(profile_ / L"last-local-directory");
            if (pb::Path(saved.toStdWString()).is_absolute() && QDir(saved).exists())
                return saved;
        } catch (const std::exception &) {
            // 目录是可选提示，读取失败不应阻止打开其他保险库。
        }
    }
    const auto documents = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
    return !documents.isEmpty() && QDir(documents).exists() ? documents : QDir::homePath();
}
Session::~Session() {
    cancelled_ = true;
    previewPool_.clear();
    previewPool_.waitForDone();
    watcher_.waitForFinished();
}
void Session::fail(const QString &value) {
    error_ = value;
    Q_EMIT changed();
}
void Session::clearError() {
    if (!error_.isEmpty())
        fail({});
}
void Session::run(std::function<Done()> task) {
    if (busy_)
        return;
    busy_ = true;
    error_.clear();
    taskGeneration_ = generation_;
    cancelled_ = false;
    Q_EMIT changed();
    watcher_.setFuture(QtConcurrent::run([this, task = std::move(task)]() -> Done {
        try {
            return task();
        } catch (const pb::KeyRejected &) {
            return [this] { fail(tr("请检查主密码或恢复密钥")); };
        } catch (const std::exception &e) {
            auto message = QString::fromUtf8(e.what());
            return [this, message] { fail(message); };
        }
    }));
}
void Session::lock() {
    ++generation_;
    previewPool_.clear();
    cancelled_ = true;
    if (auto dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget()))
        dialog->reject();
    exportProgress_ = -1;
    icons_.clear();
    grants_.clear();
    if (setup_)
        setup_->reset();
    picker_.reset();
    guideIndex_ = -1;
    discardDraft();
    books_.reset();
    logins_.reset();
    access_.reset();
    address_.clear();
    error_.clear();
    Q_EMIT locked();
    Q_EMIT changed();
}
std::shared_ptr<pb::Vault> Session::view(bool bookmarks) const {
    auto result = bookmarks ? books_ : logins_;
    if (!result)
        throw pb::Fault("请先解锁保险库");
    return result;
}
void Session::openStore(const std::shared_ptr<pb::RevisionStore> &store, const QString &path, bool created,
                        bool keepHello) {
    auto books = pb::Vault::view(store, profile_, true);
    auto passwords = pb::Vault::view(store, profile_, false);
    if (!keepHello)
        hello_.reset();
    if (setup_)
        setup_->reset();
    icons_.clear();
    grants_.clear();
    discardDraft();
    books_ = std::move(books);
    logins_ = std::move(passwords);
    ++generation_;
    const auto previousDirectory = vaultParent(location_);
    location_ = path;
    previewPool_.clear();
    leaveConnection();
    auto bytes = path.toUtf8();
    try {
        std::filesystem::create_directories(profile_);
        pb::writeAtomic(profile_ / L"last-location", pb::Bytes(bytes.begin(), bytes.end()));
        // 最近库切换到 WebDAV 时才单独保留本地目录，平时直接复用 last-location。
        // 选择框取消、解锁失败和单独导出备份均不会进入此处。
        if (!previousDirectory.isEmpty() && vaultParent(path).isEmpty()) {
            const auto directory = previousDirectory.toUtf8();
            pb::writeAtomic(profile_ / L"last-local-directory", pb::Bytes(directory.begin(), directory.end()));
        }
    } catch (const std::exception &e) {
        fail(QString::fromUtf8(e.what()));
    }
    Q_EMIT changed();
    Q_EMIT libraryOpened();
    if (created)
        showRecovery();
}
void Session::openLocal(const QString &file, const QString &pass, bool create) {
    if (file.isEmpty() || pass.isEmpty()) {
        fail(tr("请选择文件并输入主密码或恢复密钥"));
        return;
    }
    auto key = std::make_shared<Secret>(pass);
    run([=, this] {
        pb::Path path(file.toStdWString());
        auto store = create ? pb::SqlVault::create(path, key->value) : pb::SqlVault::unlock(path, key->value);
        return [=, this] { openStore(store, file, create); };
    });
}
void Session::leaveConnection() {
    address_.clear();
    access_.reset();
}
bool Session::resumeRemote() {
    if (opened() || busy_ ||
        !(location_.startsWith("https://", Qt::CaseInsensitive) ||
          location_.startsWith("http://", Qt::CaseInsensitive)))
        return false;
    try {
        auto saved = pb::rememberedAccess(location_.toStdWString());
        if (!saved)
            return false;
        address_ = location_;
        access_ = std::move(saved);
        return true;
    } catch (const std::exception &e) {
        fail(QString::fromUtf8(e.what()));
        return false;
    }
}
void Session::inspect(const QString &address, const QString &user, const QString &pass) {
    if (busy_)
        return;
    leaveConnection();
    auto access = std::make_shared<pb::DavCredentials>();
    access->user = user.toStdWString();
    access->password = pass.toStdWString();
    const auto url = address.trimmed();
    const bool home = !opened();
    run([=, this] {
        const bool exists = pb::inspectWebDAV(url.toStdWString(), access->user, access->password, home);
        return [=, this] {
            if (!exists && !home) {
                fail(tr("目录为空。可在备份与恢复中将当前库恢复到此目录。"));
                return;
            }
            address_ = url;
            access_ = access;
            Q_EMIT connected(exists, url);
        };
    });
}
void Session::openRemote(const QString &pass, bool create) {
    if (!access_ || pass.isEmpty()) {
        fail(tr("请输入保险库主密码或恢复密钥"));
        return;
    }
    auto access = access_;
    auto url = address_;
    auto key = std::make_shared<Secret>(pass);
    run([=, this]() -> Done {
        try {
            if (create && pb::inspectWebDAV(url.toStdWString(), access->user, access->password, true))
                throw pb::RemoteVaultExists();
            auto store = pb::openRemoteVault(pb::vaultWebDAV(url.toStdWString(), access->user, access->password),
                                             key->value, create);
            return [=, this] { openStore(store, url, create); };
        } catch (const pb::RemoteVaultExists &) {
            return [=, this] {
                Q_EMIT connected(true, url);
                fail(tr("此目录已有保险库，请解锁"));
            };
        }
    });
}
void Session::windowsHello(const QString &pass) {
    if (!owner_ || busy_)
        return;
    HWND owner = reinterpret_cast<HWND>(owner_->winId());
    auto path = location_;
    auto quick = hello_;
    if (!opened() && quick) {
        run([=, this] {
            std::shared_ptr<pb::SqlVault> store;
            quick->withVerifiedKey(
                owner,
                [&](const pb::Bytes &bytes) {
                    auto key = pb::base64(bytes);
                    pb::ui::WipeBuffer wipe{key};
                    store = pb::SqlVault::open(path.toStdWString(), key, true);
                },
                &cancelled_);
            return [=, this] { openStore(store, path, false, true); };
        });
    } else if (opened() && quick) {
        hello_.reset();
        Q_EMIT changed();
    } else if (opened() && !pass.isEmpty() && std::dynamic_pointer_cast<pb::SqlVault>(books_->storage())) {
        auto secret = std::make_shared<Secret>(pass);
        run([=, this] {
            auto store = pb::SqlVault::open(path.toStdWString(), secret->value);
            if (!pb::verifyWindowsHello(owner, L"启用本次会话的 Windows Hello", &cancelled_))
                throw pb::Fault("验证已取消");
            auto key = std::make_shared<pb::SessionUnlockKey>(store->recoveryKey());
            return [this, key] { hello_ = key; };
        });
    }
}
void Session::recovery(const QString &pass) {
    if (!opened())
        return;
    auto store = books_->storage();
    auto key = std::make_shared<Secret>(pass);
    run([=, this] {
        store->verifyMasterPassword(key->value);
        return [this] { showRecovery(); };
    });
}
void Session::showRecovery() {
    if (!opened())
        return;
    auto key = pb::ui::recoveryKeyText(books_->storage()->recoveryKey());
    pb::ui::WipeBuffer wipe{key};
    pb::ui::RecoveryKeySource source{pb::wide(books_->storage()->name()), location_.toStdWString(),
                                     !std::dynamic_pointer_cast<pb::SqlVault>(books_->storage())};
    RecoveryView dialog(owner_, std::move(source), key);
    connect(this, &Session::locked, &dialog, &RecoveryView::revoke);
    dialog.present();
}
void Session::backup(const QString &file, const QString &password, bool restore) {
    if (!opened() || file.isEmpty() || password.isEmpty())
        return;
    if (QFileInfo(file) == QFileInfo(location_)) {
        fail(tr("请选择其他文件，避免覆盖当前保险库"));
        return;
    }
    auto source = books_->storage();
    auto key = std::make_shared<Secret>(password);
    // 替换只适用于系统保存选择器已明确确认的已有文件。
    const bool replace = !restore && QFileInfo::exists(file);
    run([=, this]() -> Done {
        pb::SqlVault::backup(*source, file.toStdWString(), key->value, replace);
        if (restore) {
            auto store = pb::SqlVault::open(file.toStdWString(), key->value);
            return [=, this] { openStore(store, file, false); };
        }
        return [this] { Q_EMIT notice(tr("备份已保存")); };
    });
}
void Session::restoreRemote(const QString &url, const QString &user, const QString &password,
                            const QString &master) {
    if (!opened())
        return;
    auto source = std::dynamic_pointer_cast<pb::SqlVault>(books_->storage());
    if (!source || master.isEmpty()) {
        fail(tr("请选择本地保险库并设置远端主密码"));
        return;
    }
    auto access = std::make_shared<pb::DavCredentials>();
    access->user = user.toStdWString();
    access->password = password.toStdWString();
    auto key = std::make_shared<Secret>(master);
    run([=, this] {
        if (pb::inspectWebDAV(url.toStdWString(), access->user, access->password, true))
            throw pb::RemoteVaultExists();
        pb::restoreRemoteVault(pb::vaultWebDAV(url.toStdWString(), access->user, access->password), key->value,
                               *source);
        return [this] { Q_EMIT notice(tr("已恢复到 WebDAV")); };
    });
}
