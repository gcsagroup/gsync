// Qt WebDAV 窗口的服务状态与配置。发布和保存始终使用同一数据目录。
#include "service.hpp"
#include "login_actions.hpp"

using namespace pb::davhost;
namespace {
QVariantMap publicSettings(const ServiceProfile &entry) {
    return {{"https", entry.https}, {"host", entry.host}, {"port", entry.port}, {"user", entry.user}};
}
}

DavService::DavService(const pb::Path &profile, pb::Path root) : profiles_(profile), root_(std::move(root)) {
    loadSettings(root_.empty());
}
void DavService::loadSettings(bool latest) {
    saved_.clear();
    QString problem;
    try {
        // 手动清空目录不等于回到最近一次配置，不能把旧账号带到空路径或新目录。
        if (latest || root_.is_absolute()) {
            if (const auto entry = profiles_.find(root())) {
                if (latest)
                    root_ = entry->directory.toStdWString();
                saved_ = publicSettings(*entry);
            }
        }
    } catch (const std::exception &) {
        problem = tr("无法读取已保存的同步服务配置，请检查当前 Windows 账号和配置文件。");
    }
    if (latest && root_.empty())
        root_ = defaultDataDirectory();
    reloadDirectories();
    if (!problem.isEmpty())
        error_ = problem;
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
    loadSettings(false);
    Q_EMIT savedChanged();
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
    try {
        ServiceProfile settings{root(), host, user, password, port, https};
        if (password.isEmpty() && !saved_.isEmpty() && saved_.value("user") == user) {
            if (auto previous = profiles_.find(root()); previous && previous->user == user)
                settings.password = previous->password;
        }
        listen(settings);
        // 监听已成功，配置写入失败时保留运行状态并明确报告，不能把失败的写入当作已记住。
        try {
            profiles_.save(settings);
            saved_ = publicSettings(settings);
            Q_EMIT savedChanged();
        } catch (const std::exception &) {
            error_ = tr("服务已启动，但配置未保存。请检查本机配置目录后重试。");
        }
    } catch (const std::exception &e) {
        error_ = QString::fromUtf8(e.what());
    }
    Q_EMIT changed();
}

bool DavService::resumeAtLogin() {
    if (running())
        return true;
    bool done = true;
    try {
        if (saved_.isEmpty()) {
            if (error_.isEmpty())
                error_ = tr("请先打开同步服务并成功启动一次，今后登录时将自动恢复。");
        } else {
            // 登录时磁盘可能尚未挂载。不能自动新建空目录或回退到另一个网卡。
            if (!std::filesystem::is_directory(root_))
                throw pb::Fault("上次的数据目录不可用，未自动启动服务。");
            const auto entry = profiles_.find(root());
            if (!entry || publicSettings(*entry) != saved_)
                throw pb::Fault("已保存的配置发生变化，请手动启动服务。");
            listen(*entry);
        }
    } catch (const SettingError &e) {
        done = e.setting != Setting::address;
        error_ = done ? QString::fromUtf8(e.what()) : tr("上次的监听地址 %1 不可用，未自动启动服务。")
                                                     .arg(saved_.value("host").toString());
    } catch (const std::exception &e) {
        error_ = QString::fromUtf8(e.what());
    }
    Q_EMIT changed();
    return done;
}

void DavService::listen(const ServiceProfile &settings) {
    // 选定目录后其他会话可能已经修改过清单，启动时重新读取再发布。
    reloadDirectories();
    if (!configReady_)
        throw pb::Fault(error_.toStdString());
    if (settings.port <= 0 || settings.port > 65535)
        throw pb::Fault("端口须为 1–65535");
    auto mode = settings.https ? Mode::https : settings.host == "127.0.0.1" ? Mode::local : Mode::privateHttp;
    auto url = endpoint(mode, settings.host.toStdWString(), settings.port);
    auto pass = settings.password.toStdWString();
    pb::ui::WipeBuffer wipe{pass};
    auto auth = authorization(settings.user.toStdWString(), pass);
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
