#include "service.hpp"
#include "login_actions.hpp"
#include <QPainter>

using namespace pb::davhost;
DavService::DavService(pb::Path profile) : profile_(std::move(profile)) {
    try {
        folders_ = loadDirectories(profile_ / L"webdav-directories.json");
        configReady_ = true;
    } catch (const std::exception &e) {
        error_ = QString::fromUtf8(e.what());
    }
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
QIcon DavService::trayIcon() const {
    const QIcon brand(QStringLiteral(":/Gsync.ico"));
    const QIcon status(QStringLiteral(":") + statusIcon().path());
    QIcon result;
    for (int size : {16, 20, 24, 32, 40, 48, 64, 128, 256}) {
        QPixmap layer(size, size);
        layer.fill(Qt::transparent);
        const int badge = qRound(size * 0.48);
        {
            QPainter painter(&layer);
            brand.paint(&painter, layer.rect());
            status.paint(&painter, QRect(size - badge, size - badge, badge, badge));
        }
        result.addPixmap(layer);
    }
    return result;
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
    for (const auto &folder : folders_)
        result << row(folder.name);
    return result;
}
void DavService::start(bool https, const QString &host, int port, const QString &folder, const QString &user,
                       const QString &password) {
    if (running() || !configReady_)
        return;
    try {
        if (port <= 0 || port > 65535)
            throw pb::Fault("端口须为 1–65535");
        if (folder.trimmed().isEmpty())
            throw pb::Fault("请选择数据目录");
        auto mode = https ? Mode::https : host == "127.0.0.1" ? Mode::local : Mode::privateHttp;
        auto url = endpoint(mode, host.toStdWString(), port);
        auto name = user.toStdWString(), pass = password.toStdWString();
        pb::ui::WipeBuffer wipe{pass};
        if (auto issue = usernameIssue(name))
            throw pb::Fault(issue);
        auto auth = authorization(name, pass);
        server_ = std::make_unique<Server>(
            url, folder.toStdWString(), std::move(auth),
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
            const auto removed = std::erase_if(next, [&](const auto &d) { return d.name == name.toStdWString(); });
            if (!removed)
                throw pb::Fault("未找到此目录");
        }
        auto persist = [&] { saveDirectories(profile_ / L"webdav-directories.json", folders_, next); };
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
