// 原生扩展协议仍由既有消息桥认证。网站授权限定于浏览器配置、HTTPS 来源和当前解锁代次。
#include "session.hpp"
#include "browser_credentials.hpp"
#include "login_actions.hpp"
#include "credential_prompt.hpp"
#include "image_thumbnail.hpp"
#include <shellapi.h>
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
namespace {
// 只提取检测过的本机程序图标。图标缺失时仍可启动该浏览器，界面使用通用图标。
QString installedBrowserIcon(const pb::Path &path) {
    HICON handle{};
    ExtractIconExW(path.c_str(), 0, &handle, nullptr, 1);
    if (!handle)
        return {};
    const auto image = QImage::fromHICON(handle);
    DestroyIcon(handle);
    return pngDataUrl(image);
}
} // namespace

QVariantList Session::browserStates() const {
    // 只缓存每个通道当前路径的图标，切回应用时重新检测安装和卸载，不沿用失效的启动路径。
    struct Icon { pb::Path path; QString url; };
    static std::array<Icon, pb::browserTargets.size()> icons;
    const bool ready = setup_ && bridge_;
    QVariantList result;
    for (size_t i = 0; i < pb::browserTargets.size(); ++i) {
        const auto &target = pb::browserTargets[i];
        const auto path = pb::browserExecutable(target);
        auto &icon = icons[i];
        if (icon.path != path)
            icon = {path, path.empty() ? QString{} : installedBrowserIcon(path)};
        const bool available = ready && !path.empty();
        const auto status = available ? QString::fromStdWString(setup_->status(i))
                                      : ready ? tr("未检测到浏览器") : tr("不可用");
        result.append(QVariantMap{
            {"name", QString::fromWCharArray(target.name)},
            {"icon", icon.url},
            {"available", available},
            {"synced", available && setup_->hasSynced(i)},
            {"status", status}
        });
    }
    return result;
}
void Session::pairBrowser(int index) {
    if (!opened() || !bridge_ || !setup_ || index < 0 || size_t(index) >= pb::browserTargets.size() || busy())
        return;
    try {
        guideAction("close");
        clearError();
        if (auto install = setup_->begin(index)) {
            install_ = std::move(*install);
            guideIndex_ = index;
            Q_EMIT guideStep(index, "start", QString::fromWCharArray(pb::browserTargets[index].managementPage));
        }
    } catch (const std::exception &e) {
        fail(QString::fromUtf8(e.what()));
    }
    Q_EMIT browserChanged();
}
// 直连在原窗口等待已认证的回执，避免从桌面导航到浏览器私有的扩展页。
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
    if (action == "direct") {
        picker_.reset();
        const bool resume = setup_->setDirect(index, true);
        Q_EMIT guideStep(index, resume ? "resume" : "direct", {});
        return;
    }
    if (action != "manager" && action != "open")
        return;
    try {
        const bool manager = action == "manager", firefox = index == 2;
        const auto management = QString::fromWCharArray(pb::browserTargets[index].managementPage);
        // “打开浏览器”只启动程序，不附带网址、邀请或用户输入。
        QStringList arguments;
        if (manager) {
            QApplication::clipboard()->setText(management);
            picker_ = std::make_unique<pb::install_guide::ExtensionPicker>(install_.executable, firefox);
            arguments.append(management);
        }
        if (!QProcess::startDetached(QString::fromStdWString(install_.executable.native()), arguments))
            throw pb::Fault("无法打开浏览器，请重试");
        if (manager) {
            setup_->setDirect(index, false);
            const auto path = firefox ? install_.directory / L"manifest.json" : install_.directory;
            Q_EMIT guideStep(index, "load", QString::fromStdWString(path.native()));
        }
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
                if (guideIndex_ == int(pb::browserIndex(channel))) {
                    picker_.reset();
                    Q_EMIT guideStep(guideIndex_, "paired", {});
                }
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
                    if (!askWebsiteAccess(*this, owner_, QString::fromUtf8(channel.data(), channel.size()), QString::fromStdString(origin)) ||
                        epoch != generation_ || !opened())
                        throw pb::Fault("未获网站凭据授权");
                    grants_.insert(grant);
                }
                return pb::browserCredential(*logins_, request, origin);
            }
            if (command == "browser.synced" && !channel.empty()) {
                setup_->connected(pb::browserIndex(channel), request.at("installationId").get<std::string>());
                if (guideIndex_ == int(pb::browserIndex(channel)) &&
                    setup_->progress(guideIndex_) == pb::BrowserProgress::synced) {
                    picker_.reset();
                    Q_EMIT guideStep(guideIndex_, "done", {});
                }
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
