// 先读站点默认图标，再查首页声明的同源图标。网络响应始终作为限量数据处理。
#include "site_icons.hpp"
#include "gumbo.h"
#include "login_actions.hpp"
#include <memory>
#include <utility>
#include "image_thumbnail.hpp"
#include <QNetworkReply>
#include <QTimer>

namespace {
// 显式默认端口与省略端口属于同一来源，共用缓存和在途请求。
QUrl canonicalPort(QUrl url) {
    if ((url.scheme() == "https" && url.port() == 443) || (url.scheme() == "http" && url.port() == 80))
        url.setPort(-1);
    return url;
}
}

QUrl SiteIcons::declaredIcon(const QByteArray &html, const QUrl &page, const QUrl &site) {
    auto options = kGumboDefaultOptions;
    options.max_errors = 0; // 只消费解析树，不为截断的首页前缀保留语法诊断。
    const auto destroy = [&options](GumboOutput *doc) { gumbo_destroy_output(&options, doc); };
    std::unique_ptr<GumboOutput, decltype(destroy)> doc(
        gumbo_parse_with_options(&options, html.constData(), html.size()), destroy);
    if (!doc || !doc->root || doc->root->type != GUMBO_NODE_ELEMENT)
        return {};
    const auto document = canonicalPort(page.adjusted(QUrl::RemoveFragment));
    QUrl href;
    const auto &children = doc->root->v.element.children;
    for (unsigned i = 0; i < children.length; ++i) {
        auto *head = static_cast<GumboNode *>(children.data[i]);
        if (head->type != GUMBO_NODE_ELEMENT || head->v.element.tag != GUMBO_TAG_HEAD)
            continue;
        const auto &tags = head->v.element.children;
        // 仅首个带 href 的 base 决定相对路径，后续声明不能改变已经选定的来源。
        auto base = document;
        for (unsigned j = 0; j < tags.length; ++j) {
            auto *node = static_cast<GumboNode *>(tags.data[j]);
            if (node->type != GUMBO_NODE_ELEMENT || node->v.element.tag != GUMBO_TAG_BASE)
                continue;
            if (auto *link = gumbo_get_attribute(&node->v.element.attributes, "href")) {
                const QUrl value(QString::fromUtf8(link->value).trimmed());
                if (value.isValid())
                    base = document.resolved(value);
                break;
            }
        }
        for (unsigned j = 0; j < tags.length; ++j) {
            auto *node = static_cast<GumboNode *>(tags.data[j]);
            if (node->type != GUMBO_NODE_ELEMENT || node->v.element.tag != GUMBO_TAG_LINK)
                continue;
            const auto &el = node->v.element;
            auto *link = gumbo_get_attribute(&el.attributes, "href");
            auto *rel = gumbo_get_attribute(&el.attributes, "rel");
            if (!link || !rel)
                continue;
            const auto tokens = QByteArray(rel->value).simplified().toLower().split(' ');
            if (!tokens.contains("icon") && !tokens.contains("apple-touch-icon"))
                continue;
            const auto value = QString::fromUtf8(link->value).trimmed();
            if (value.isEmpty() || value.startsWith('#'))
                continue;
            const auto candidate = canonicalPort(base.resolved(QUrl(value)).adjusted(QUrl::RemoveFragment));
            // 保留用户信息参与比较，拒绝夹带凭据的地址，也不把首页再作为图片请求一次。
            if (candidate.isValid() && candidate != document &&
                candidate.adjusted(QUrl::RemovePath | QUrl::RemoveQuery) == site) {
                href = candidate;
                if (tokens.contains("icon"))
                    return href;
            }
        }
    }
    return href;
}

QUrl SiteIcons::origin(const QString &address) const {
    const QUrl url(QString::fromStdWString(pb::ui::loginWebsite(address.trimmed().toStdString())), QUrl::StrictMode);
    if (!url.isValid() || (url.scheme() != "https" && url.scheme() != "http") || url.host().isEmpty())
        return {};
    return canonicalPort(url.adjusted(QUrl::RemoveUserInfo | QUrl::RemovePath | QUrl::RemoveQuery | QUrl::RemoveFragment));
}

QString SiteIcons::lookup(const QUrl &site) {
    if (site.isEmpty() || site != origin(site.toString()))
        return {};
    if (auto *value = cache_.object(site))
        return *value;
    if (!pending_.contains(site)) {
        pending_.insert(site);
        queue_.enqueue(site);
        pump();
    }
    return {};
}

void SiteIcons::fetch(const QUrl &url, bool html, Received received) {
    QNetworkRequest req(url);
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::SameOriginRedirectPolicy);
    req.setAttribute(QNetworkRequest::CookieLoadControlAttribute, QNetworkRequest::Manual);
    req.setAttribute(QNetworkRequest::CookieSaveControlAttribute, QNetworkRequest::Manual);
    req.setAttribute(QNetworkRequest::AuthenticationReuseAttribute, QNetworkRequest::Manual);
    req.setMaximumRedirectsAllowed(3);
    auto *reply = network_.get(req);
    replies_.insert(reply);
    constexpr int limit = 256 * 1024;
    reply->setReadBufferSize(limit + 1);
    // 首页只需前缀；超限的图标直接丢弃，不让慢站点占住所有并发名额。
    connect(reply, &QIODevice::readyRead, reply, [reply, html] {
        if (reply->bytesAvailable() > limit) {
            if (html)
                reply->setProperty("htmlPrefix", reply->read(limit));
            reply->abort();
        }
    });
    QTimer::singleShot(5000, reply, [reply] { if (reply->isRunning()) reply->abort(); });
    connect(reply, &QNetworkReply::finished, this, [this, reply, received = std::move(received)] {
        const bool current = replies_.remove(reply);
        reply->deleteLater();
        if (!current)
            return;
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        QByteArray body;
        if (status >= 200 && status < 300) {
            if (reply->error() == QNetworkReply::NoError)
                body = reply->read(limit);
            else
                body = reply->property("htmlPrefix").toByteArray();
        }
        received(std::move(body), reply->url());
    });
}

void SiteIcons::pump() {
    while (active_ < 4 && !queue_.isEmpty()) {
        const QUrl site = queue_.dequeue();
        ++active_;
        const auto standard = site.resolved(QUrl("/favicon.ico"));
        fetch(standard, false, [this, site, standard](QByteArray data, QUrl) {
            auto icon = imageThumbnail(data, ThumbnailUse::SiteIcon);
            if (!icon.isEmpty())
                return finish(site, icon);
            fetch(site.resolved(QUrl("/")), true, [this, site, standard](QByteArray page, QUrl base) {
                const auto link = page.isEmpty() ? QUrl{} : declaredIcon(page, base, site);
                if (link.isEmpty() || link == standard)
                    return finish(site, {});
                fetch(link, false, [this, site](QByteArray data, QUrl) { finish(site, imageThumbnail(data, ThumbnailUse::SiteIcon)); });
            });
        });
    }
}

void SiteIcons::finish(const QUrl &site, QString image) {
    --active_;
    pending_.remove(site);
    cache_.insert(site, new QString(image));
    Q_EMIT ready(site, image);
    pump();
}

void SiteIcons::clear() {
    queue_.clear();
    pending_.clear();
    cache_.clear();
    active_ = 0;
    const auto replies = std::exchange(replies_, {});
    for (auto *reply : replies)
        reply->abort();
    network_.clearAccessCache();
}
