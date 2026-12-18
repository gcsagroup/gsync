// 管理解锁会话、最近保险库和异步任务。仅将成功打开的保险库写入本机记录。
#include "session.hpp"
#include "hello_binding.hpp"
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
    connect(this, &Session::contentsChanged, &webDavSync_, &WebDavSync::edited);
    connect(&webDavSync_, &WebDavSync::imported, this, &Session::contentsChanged);
    previewPool_.setMaxThreadCount(2);
    // 允许新地址先返回，同时限制快速反复展开菜单时仍在退出的网络任务数。
    modelListPool_.setMaxThreadCount(2);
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
    cancelHelloSetup();
    cancelAIModels();
    modelListPool_.waitForDone();
    webDavSync_.reset();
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
    cancelHelloSetup();
    cancelAIModels();
    webDavSync_.reset();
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
void Session::openStore(const std::shared_ptr<pb::RevisionStore> &store, const QString &path, bool created) {
    auto books = pb::Vault::view(store, profile_, true);
    auto passwords = pb::Vault::view(store, profile_, false);
    cancelHelloSetup();
    // 主密码、恢复密钥和系统验证打开的库都使用相同的授权查询，远端库不继承本地开关。
    const auto local = std::dynamic_pointer_cast<pb::SqlVault>(store);
    helloFile_ = local ? path : QString{};
    hello_ = local && HelloBinding::hasRecords(profile_, path) &&
             HelloBinding(profile_, path, local->fileSalt()).registered();
    if (setup_)
        setup_->reset();
    icons_.clear();
    grants_.clear();
    discardDraft();
    books_ = std::move(books);
    logins_ = std::move(passwords);
    ++generation_;
    cancelAIModels();
    const auto previousDirectory = vaultParent(location_);
    location_ = path;
    webDavSync_.attach(profile_, books_, location_);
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
    // 已打开本地库时只允许走独立的绑定流程，不能经首页回调切换到直连会话。
    if (busy_ || (opened() && std::dynamic_pointer_cast<pb::SqlVault>(books_->storage())))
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
                fail(tr("此目录没有保险库，请选择已有保险库的目录。"));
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
void Session::setupWindowsHello(const QString &pass) {
    auto store = books_ ? std::dynamic_pointer_cast<pb::SqlVault>(books_->storage()) : nullptr;
    if (!store || hello_ || busy_ || helloRequest_) {
        Q_EMIT helloSetupFinished(tr("当前无法设置 Windows Hello，请稍后重试。"), false);
        return;
    }
    // 模态弹窗独占输入。任务进度和错误只在弹窗显示，避免整页切换禁用色或重排列表。
    struct Result {
        QString error;
        bool showSettings{};
        std::shared_ptr<HelloBinding::Enrollment> enrollment;
    };
    const auto owner = owner_ ? reinterpret_cast<HWND>(owner_->winId()) : nullptr;
    helloRequest_ = std::make_shared<std::atomic_bool>(false);
    auto request = helloRequest_;
    auto secret = pass.isEmpty() ? nullptr : std::make_unique<Secret>(pass);
    QtConcurrent::run([store, owner, request, profile = profile_, file = location_,
                       secret = std::move(secret)]() mutable -> Result {
        try {
            if (!secret) {
                pb::checkWindowsHello(request.get());
                return {};
            }
            // 只复验当前库，避免重新按路径打开同名文件。等待系统窗口前释放主密码副本。
            store->verifyMasterPassword(secret->value);
            secret.reset();
            pb::checkWindowsHello(request.get());
            return {{}, false, std::make_shared<HelloBinding::Enrollment>(profile, file, owner, *store)};
        } catch (const pb::HelloSetupRequired &e) {
            return {QString::fromUtf8(e.what()), true, {}};
        } catch (const std::exception &e) {
            return {QString::fromUtf8(e.what()), false, {}};
        }
    }).then(this, [this, request](Result result) {
        // 关闭后立即重开也不能接收上一轮的成功回执或错误。
        if (request != helloRequest_)
            return;
        helloRequest_.reset();
        if (result.enrollment) {
            try {
                result.enrollment->commit();
                hello_ = true;
                Q_EMIT changed();
            } catch (const std::exception &) {
                result.error = tr("无法保存 Windows Hello 授权，请检查本机配置目录的写入权限。");
            }
        }
        Q_EMIT helloSetupFinished(result.error, result.showSettings);
    });
}
void Session::cancelHelloSetup() {
    if (helloRequest_) {
        *helloRequest_ = true;
        helloRequest_.reset();
    }
}
void Session::disableWindowsHello() {
    if (!opened() || busy_ || !hello_)
        return;
    const auto store = std::dynamic_pointer_cast<pb::SqlVault>(books_->storage());
    if (!store) return;
    try {
        HelloBinding(profile_, location_, store->fileSalt()).remove();
        hello_ = false;
        clearError();
        Q_EMIT changed();
    } catch (const std::exception &e) {
        fail(QString::fromUtf8(e.what()));
    }
}
void Session::selectHelloFile(const QString &file) {
    if (opened()) return;
    helloFile_ = file;
    hello_ = false;
    Q_EMIT changed();
    if (!HelloBinding::hasRecords(profile_, file)) return;
    // 只有曾经授权的路径才后台读取文件头。不能阻塞解锁页或把前一个文件的回执给新选择。
    QtConcurrent::run([profile = profile_, file] {
        try {
            const auto salt = pb::SqlVault::readFileSalt(file.toStdWString());
            return HelloBinding(profile, file, salt).registered();
        } catch (const std::exception &) {
            return false;
        }
    }).then(this, [this, file, generation = generation_](bool enabled) {
        if (!opened() && generation == generation_ && helloFile_ == file) {
            hello_ = enabled;
            Q_EMIT changed();
        }
    });
}
void Session::unlockWithWindowsHello() {
    if (opened() || busy_ || !hello_ || !owner_)
        return;
    const auto owner = reinterpret_cast<HWND>(owner_->winId());
    const auto path = helloFile_;
    run([=, this] {
        auto store = HelloBinding::unlock(profile_, path, owner, cancelled_);
        return [=, this] { openStore(store, path, false); };
    });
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
