// Qt WebDAV 窗口的服务状态与配置。发布和保存始终使用同一数据目录。
#include "service.hpp"
#include "login_actions.hpp"

using namespace pb::davhost;
DavService::DavService(pb::Path root) : root_(std::move(root)) {
    reloadDirectories();
}
void DavService::reloadDirectories() {
    // 换目录时先撤下上一组地址。清单不可读时禁止编辑或启动，不能把上一组名称写入新位置。
    configReady_ = false;
    folders_.clear();
    try {
        folders_ = loadDirectories(root_);
        configReady_ = true;
        error_.clear();
    } catch (const std::exception &e) {
        error_ = QString::fromUtf8(e.what());
    }
}
void DavService::selectRoot(const QString &folder) {
    if (running())
        return;
    root_ = folder.toStdWString();
    reloadDirectories();
    Q_EMIT rootChanged();
    Q_EMIT changed();
}
DavService::~DavService() {
    if (server_) {
        server_->requestStop();
        server_.reset();
    }
}
QUrl DavService::statusIcon() const {
    if (stopping_)
        return QUrl(QStringLiteral("qrc:/icons/service-stopping.svg"));
    return running() ? QUrl(QStringLiteral("qrc:/icons/service-running.svg"))
                     : QUrl(QStringLiteral("qrc:/icons/service-stopped.svg"));
}
QString DavService::statusText() const {
    return stopping_ ? tr("正在停止") : running() ? tr("运行中") : tr("已停止");
}
QStringList DavService::addresses(bool https) {
    QStringList result;
    try {
        for (const auto &ip : pb::davhost::listenOptions(https))
            result << QString::fromStdWString(ip);
    } catch (const std::exception &e) {
        error_ = QString::fromUtf8(e.what());
        Q_EMIT changed();
    }
    return result;
}
QVariantList DavService::routes() const {
    QVariantList result;
    auto row = [&](const std::wstring &name) {
        return QVariantMap{{"name", QString::fromStdWString(name)},
                           {"url", QString::fromStdWString(directoryAddress(prefix_, name))}};
    };
    result << row(L"");
    for (const auto &name : folders_)
        result << row(name);
    return result;
}
void DavService::start(bool https, const QString &host, int port, const QString &user, const QString &password) {
    if (running())
        return;
    // 选定目录后其他会话可能已经修改过清单，启动时重新读取再发布。
    reloadDirectories();
    if (!configReady_) {
        Q_EMIT changed();
        return;
    }
    try {
        if (port <= 0 || port > 65535)
            throw pb::Fault("端口须为 1–65535");
        auto mode = https ? Mode::https : host == "127.0.0.1" ? Mode::local : Mode::privateHttp;
        auto url = endpoint(mode, host.toStdWString(), port);
        auto name = user.toStdWString(), pass = password.toStdWString();
        pb::ui::WipeBuffer wipe{pass};
        if (auto issue = usernameIssue(name))
            throw pb::Fault(issue);
        auto auth = authorization(name, pass);
        server_ = std::make_unique<Server>(
            url, root_, std::move(auth),
            [this](ULONG code) {
                QMetaObject::invokeMethod(
                    this,
                    [this, code] {
                        if (code && !stopping_)
                            error_ = tr("服务已停止（%1）").arg(code);
                        server_.reset();
                        prefix_.clear();
                        stopping_ = false;
                        Q_EMIT changed();
                    },
                    Qt::QueuedConnection);
            },
            folders_);
        prefix_ = url;
        error_.clear();
    } catch (const std::exception &e) {
        error_ = QString::fromUtf8(e.what());
    }
    Q_EMIT changed();
}
void DavService::stop() {
    if (server_ && !stopping_) {
        stopping_ = true;
        server_->requestStop();
        Q_EMIT changed();
    }
}
bool DavService::directory(const QString &name, bool add) {
    if (!configReady_ || stopping_)
        return false;
    try {
        auto next = folders_;
        if (add)
            appendDirectory(next, name.toStdWString());
        else {
            const auto removed = std::erase(next, name.toStdWString());
            if (!removed)
                throw pb::Fault("未找到此目录");
        }
        auto persist = [&] { saveDirectories(root_, folders_, next); };
        if (server_)
            server_->updateDirectories(next, persist);
        else
            persist();
        folders_ = std::move(next);
        error_.clear();
        Q_EMIT changed();
        return true;
    } catch (const std::exception &e) {
        error_ = QString::fromUtf8(e.what());
        Q_EMIT changed();
        return false;
    }
}
