// 仅在本地库解锁期间调度双向同步。网络操作不占用 Session 的前台任务通道，失败保留双方历史。
#include "webdav_sync.hpp"
#include "sql_vault.hpp"
#include "remote_vault.hpp"
#include <QScopedValueRollback>
#include <QtConcurrent>

namespace {
// 锁定后不能撤销已经提交的 HTTP 请求，但不再读取下一个对象或发布新的清单。
class SessionTransport final : public pb::VaultTransport {
  public:
    SessionTransport(const SyncAccess &access, std::shared_ptr<std::atomic_bool> revoked)
        : inner_(pb::vaultWebDAV(access.address.toStdWString(), access.server.user, access.server.password)),
          revoked_(std::move(revoked)) {}
    pb::ObjectResponse fetch(std::string_view name, std::string_view tag) override {
        check();
        auto response = inner_->fetch(name, tag);
        check();
        return response;
    }
    pb::ObjectResponse publish(std::string_view name, const pb::Bytes &bytes, std::string_view tag) override {
        check();
        return inner_->publish(name, bytes, tag);
    }
  private:
    void check() const {
        if (*revoked_) throw pb::Fault("保险库已锁定。");
    }
    std::shared_ptr<pb::VaultTransport> inner_;
    std::shared_ptr<std::atomic_bool> revoked_;
};
struct Master {
    explicit Master(const QString &text) : value(text.toStdString()) {}
    ~Master() { SecureZeroMemory(value.data(), value.size()); }
    std::string value;
};
bool hasVault(const SyncAccess &access, const pb::SqlVault &local) {
    return pb::inspectWebDAV(access.address.toStdWString(), access.server.user, access.server.password, true, local.identity());
}
}

struct WebDavSync::Context {
    Context(const pb::Path &profile, const pb::Vault &view, const QString &file, std::shared_ptr<pb::SqlVault> local)
        : binding(profile, view, file), source(std::move(local)) {}
    SyncBinding binding;
    std::shared_ptr<pb::SqlVault> source;
    std::shared_ptr<std::atomic_bool> revoked = std::make_shared<std::atomic_bool>(false);
    // 仅由串行后台任务读写。记录开始时看见的代次，不把交换期间出现的新编辑误标为已同步。
    int64_t lastLocal = -1, lastRemote = -1;
    bool exchange(pb::RevisionStore &remote) {
        if (source->identity() != remote.identity())
            throw pb::Fault("此目录属于其他保险库，请更换目录。");
        const auto localVersion = source->generation();
        const auto remoteVersion = remote.generation();
        if (remoteVersion < lastRemote)
            throw pb::Fault("远端版本已回退，已暂停写入。请核对同步目录。");
        if (localVersion == lastLocal && remoteVersion == lastRemote)
            return false;
        const bool imported = pb::synchronizeVault(*source, remote);
        lastLocal = localVersion;
        lastRemote = remoteVersion;
        return imported;
    }
};

WebDavSync::WebDavSync() {
    pool_.setMaxThreadCount(1);
    timer_.setSingleShot(true);
    connect(&timer_, &QTimer::timeout, this, &WebDavSync::synchronize);
}
WebDavSync::~WebDavSync() {
    reset();
    pool_.waitForDone();
}
void WebDavSync::reset() {
    timer_.stop();
    if (context_) *context_->revoked = true;
    context_.reset();
    access_.reset();
    peer_.reset();
    linked_ = busy_ = existing_ = again_ = false;
    error_.clear();
    Q_EMIT changed();
}
void WebDavSync::attach(const pb::Path &profile, const std::shared_ptr<pb::Vault> &vault, const QString &file) {
    reset();
    auto local = std::dynamic_pointer_cast<pb::SqlVault>(vault->storage());
    if (!local) return;
    try {
        context_ = std::make_shared<Context>(profile, *vault, file, local);
        if (!context_->binding.exists()) return;
        linked_ = true;
        access_ = context_->binding.read();
        synchronize();
    } catch (const std::exception &) {
        // 本机授权失效只影响自动同步，不能阻止本地解锁，也不自动替换旧绑定。
        error_ = tr("无法读取本机同步授权，请断开同步后重新连接服务器。");
        Q_EMIT changed();
    }
}

void WebDavSync::start(std::function<Completion()> work) {
    timer_.stop();
    busy_ = true;
    error_.clear();
    auto scope = context_;
    auto watcher = new QFutureWatcher<Completion>(this);
    connect(watcher, &QFutureWatcher<Completion>::finished, this, [this, watcher, scope] {
        watcher->deleteLater();
        if (scope != context_) return;
        auto finish = watcher->future().takeResult();
        finish();
        if (scope != context_) return;
        busy_ = false;
        if (linked_ && access_) {
            timer_.start(again_ ? 800 : error_.isEmpty() ? 20000 : 30000);
            again_ = false;
        }
        Q_EMIT changed();
    });
    watcher->setFuture(QtConcurrent::run(&pool_, [this, scope, work = std::move(work)]() -> Completion {
        try {
            if (*scope->revoked) return [] {};
            return work();
        } catch (const pb::KeyRejected &) {
            return [this] { error_ = tr("请检查远端保险库的主密码或恢复密钥。"); };
        } catch (const std::exception &e) {
            return [this, message = QString::fromUtf8(e.what())] { error_ = message; };
        }
    }));
    Q_EMIT changed();
}

void WebDavSync::inspect(const QString &address, const QString &user, const QString &password) {
    if (!context_ || busy_ || linked_) return;
    auto candidate = std::make_shared<SyncAccess>();
    candidate->address = address.trimmed();
    candidate->server.user = user.trimmed().toStdWString();
    candidate->server.password = password.toStdWString();
    access_.reset();
    start([this, candidate, scope = context_] {
        const bool exists = hasVault(*candidate, *scope->source);
        return [this, candidate, exists] {
            existing_ = exists;
            access_ = candidate;
            Q_EMIT inspected(exists);
        };
    });
}
void WebDavSync::cancel() {
    if (linked_ || busy_) return;
    access_.reset();
    error_.clear();
    Q_EMIT changed();
}
void WebDavSync::confirm(const QString &master) {
    if (!context_ || busy_ || linked_ || !access_ || master.isEmpty()) return;
    auto password = std::make_shared<Master>(master);
    start([this, scope = context_, access = access_, existing = existing_, password] {
        auto &local = *scope->source;
        auto transport = std::make_shared<SessionTransport>(*access, scope->revoked);
        std::shared_ptr<pb::RevisionStore> remote;
        bool importedRows = false;
        if (existing) {
            remote = pb::openRemoteVault(transport, password->value, false);
            importedRows = scope->exchange(*remote);
        } else {
            // 本地库和远端库使用不同的盐和派生算法。复验一次主密码即可创建可独立解锁的远端库。
            local.verifyMasterPassword(password->value);
            if (*scope->revoked || hasVault(*access, local)) throw pb::Fault("目标目录已变化，请返回重新检查。");
            const auto before = local.generation();
            remote = pb::restoreRemoteVault(transport, password->value, local);
            scope->lastLocal = before;
            scope->lastRemote = 1;
        }
        auto key = remote->recoveryKey();
        access->remoteKey = pb::base64(key);
        SecureZeroMemory(key.data(), key.size());
        return [this, scope, remote, importedRows] {
            peer_ = remote;
            linked_ = true;
            try {
                scope->binding.save(*access_);
            } catch (const std::exception &) {
                error_ = tr("同步已开启，但未能保存授权。下次解锁后请重新连接。");
            }
            if (importedRows) {
                QScopedValueRollback guard(again_);
                Q_EMIT imported();
            }
            Q_EMIT established();
        };
    });
}
void WebDavSync::edited() {
    if (!linked_ || !access_) return;
    if (busy_) again_ = true;
    else timer_.start(800);
}
void WebDavSync::synchronize() {
    if (!context_ || !linked_ || busy_ || !access_) return;
    start([this, scope = context_, access = access_, remote = peer_]() mutable {
        // 恢复授权只允许打开已存在的同一库。目录被清空也不能静默重建、回灌数据。
        if (!remote) {
            auto transport = std::make_shared<SessionTransport>(*access, scope->revoked);
            remote = pb::openRemoteVault(transport, access->remoteKey, false, true);
        }
        const bool importedRows = scope->exchange(*remote);
        return [this, remote, importedRows] {
            peer_ = remote;
            if (importedRows) {
                // 刷新列表同样会触发 contentsChanged，不能将自身拉取的记录当成新编辑再上传。
                QScopedValueRollback guard(again_);
                Q_EMIT imported();
            }
        };
    });
}
void WebDavSync::unlink() {
    if (!linked_ || busy_) return;
    try {
        context_->binding.remove();
        timer_.stop();
        access_.reset();
        peer_.reset();
        context_->lastLocal = context_->lastRemote = -1;
        linked_ = false;
        error_.clear();
    } catch (const std::exception &) {
        error_ = tr("无法移除本机同步授权，请检查文件权限。");
    }
    Q_EMIT changed();
}
