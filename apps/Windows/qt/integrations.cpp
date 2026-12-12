// 原生扩展协议仍由既有消息桥认证。网站授权限定于浏览器配置、HTTPS 来源和当前解锁代次。
#include "session.hpp"
#include "browser_credentials.hpp"
#include "login_actions.hpp"
#include <QMessageBox>
#include <QScopedValueRollback>
#include <QTimer>
#include <QProcess>
#include <QApplication>
#include <QClipboard>

void Session::attach(QWindow *window, HWND receiver) {
    owner_ = window;
    try {
        setup_ = std::make_unique<pb::BrowserSetup>(profile_);
        bridge_ = std::make_unique<pb::BrowserBridge>(receiver, profile_);
        auto timer = new QTimer(this);
        connect(timer, &QTimer::timeout, this, [this] {
            if (setup_->expire()) {
                Q_EMIT browserChanged();
                if (guideIndex_ >= 0 && setup_->progress(guideIndex_) == pb::BrowserProgress::expired) {
                    picker_.reset();
                    Q_EMIT guideStep(guideIndex_, "expired", {});
                }
            }
            if (picker_ &&
                picker_->select(guideIndex_ == 2 ? install_.directory / L"manifest.json" : install_.directory)) {
                picker_.reset();
                Q_EMIT guideStep(guideIndex_, "wait", {});
            }
        });
        timer->start(1000);
    } catch (const std::exception &e) {
        fail(QString::fromUtf8(e.what()));
    }
}
QStringList Session::browserStates() const {
    QStringList result;
    for (int i = 0; i < 3; ++i)
        result << (setup_ ? QString::fromStdWString(setup_->status(i)) : tr("不可用"));
    return result;
}
void Session::pairBrowser(int index) {
    if (!opened() || !bridge_ || !setup_ || index < 0 || index >= 3 || busy())
        return;
    try {
        guideAction("close");
        install_ = setup_->begin(index);
        guideIndex_ = index;
        Q_EMIT guideStep(index, "start", QString::fromWCharArray(pb::browserTargets[index].managementPage));
    } catch (const std::exception &e) {
        fail(QString::fromUtf8(e.what()));
    }
    Q_EMIT browserChanged();
}
// 只启动由 BrowserSetup 解析的浏览器和随包扩展，QML 只能选择预定义动作。
void Session::guideAction(const QString &action) {
    if (guideIndex_ < 0 || !setup_)
        return;
    int index = guideIndex_;
    if (action == "close") {
        picker_.reset();
        guideIndex_ = -1;
        setup_->finish(index);
        Q_EMIT browserChanged();
        return;
    }
    if (action == "renew") {
        pairBrowser(index);
        return;
    }
    if (action == "wait") {
        picker_.reset();
        Q_EMIT guideStep(index, "wait", {});
        return;
    }
    if (action != "manager" && action != "direct")
        return;
    try {
        bool manager = action == "manager", firefox = index == 2;
        const auto management = QString::fromWCharArray(pb::browserTargets[index].managementPage);
        auto url =
            manager || firefox ? management : QString::fromStdWString(install_.origin) + "popup.html#connect";
        if (manager) {
            QApplication::clipboard()->setText(management);
            picker_ = std::make_unique<pb::install_guide::ExtensionPicker>(install_.executable, firefox);
        } else if (firefox)
            setup_->resumeFirefox();
        if (!QProcess::startDetached(QString::fromStdWString(install_.executable.native()), {url}))
            throw pb::Fault("无法打开浏览器，请重试");
        Q_EMIT guideStep(index, manager ? "load" : "wait",
                         QString::fromStdWString(
                             (firefox ? install_.directory / L"manifest.json" : install_.directory).native()));
    } catch (const std::exception &e) {
        picker_.reset();
        fail(QString::fromUtf8(e.what()));
    }
}
void Session::receiveBrowser() {
    if (!bridge_)
        return;
    bridge_->receive(
        [this](std::string_view channel, bool enroll) {
            if (!opened() || busy_ || prompting_)
                throw pb::Fault("请先解锁保险库或完成当前操作");
            return enroll ? setup_->invitation(pb::browserIndex(channel))
                          : books_->browserPairingKey(false, channel);
        },
        [this](std::string_view channel, bool enroll, const pb::Json &request) -> pb::Json {
            if (enroll) {
                setup_->claim(pb::browserIndex(channel), request.at("installationId").get<std::string>());
                auto key = books_->browserPairingKey(true, channel);
                pb::ui::WipeBuffer wipe{key};
                Q_EMIT browserChanged();
                return {{"token", pb::base64(key)}};
            }
            const auto command = request.at("command").get<std::string>();
            if (command.starts_with("credential.")) {
                auto origin = pb::credentialOrigin(request.at("url").get<std::string>());
                if (channel.empty() || origin.empty())
                    throw pb::Fault("需要已配对的浏览器和 HTTPS 网站");
                auto grant = std::make_pair(
                    std::string(channel) + "/" + request.at("installationId").get<std::string>(), origin);
                if (!grants_.contains(grant)) {
                    if (request.value("automatic", false))
                        throw pb::Fault("此次解锁尚未授权自动填充");
                    QScopedValueRollback<bool> guard(prompting_, true);
                    const auto epoch = generation_;
                    if (QMessageBox::question(
                            nullptr, tr("授权网站凭据"),
                            tr("允许 %1 在本次解锁期间访问 %2 的账号？")
                                .arg(QString::fromStdString(std::string(channel)), QString::fromStdString(origin)),
                            QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes ||
                        epoch != generation_ || !opened())
                        throw pb::Fault("未获网站凭据授权");
                    grants_.insert(grant);
                }
                return pb::browserCredential(*logins_, request, origin);
            }
            if (command == "browser.synced" && !channel.empty()) {
                setup_->connected(pb::browserIndex(channel), request.at("installationId").get<std::string>());
                if (guideIndex_ == int(pb::browserIndex(channel)) &&
                    setup_->progress(guideIndex_) == pb::BrowserProgress::synced)
                    Q_EMIT guideStep(guideIndex_, "done", {});
                Q_EMIT browserChanged();
                return pb::Json::object();
            }
            if (command == "bookmarks.pull")
                return books_->browserSnapshot();
            if (command != "bookmarks.apply")
                throw pb::Fault("不支持此浏览器操作");
            auto [snapshot, changed] = books_->browserApply(request.at("items"), request.at("deleted"),
                                                            request.value("baselines", pb::Json::object()));
            if (changed)
                Q_EMIT contentsChanged();
            return snapshot;
        });
}
