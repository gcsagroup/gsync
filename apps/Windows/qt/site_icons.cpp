// 先读站点默认图标，再查首页声明的同源图标。网络响应始终作为限量数据处理。
#include "site_icons.hpp"
#include "gumbo.h"
#include "login_actions.hpp"
#include <utility>
#include <QBuffer>
#include <QImageReader>
#include <QNetworkReply>
#include <QTimer>
#include <QXmlStreamReader>

namespace {
// SVG 只接受自包含图形；图片解码器不会接触 HTML 指定的外部文件。
bool selfContainedSvg(const QByteArray &bytes) {
    QXmlStreamReader xml(bytes);
    while (!xml.atEnd()) {
        xml.readNext();
        if (xml.isDTD() || xml.isProcessingInstruction() || xml.name() == u"image" || xml.name() == u"foreignObject")
            return false;
        if (xml.isStartElement()) {
            for (const auto &attribute : xml.attributes())
                if (attribute.name() == u"href" && !attribute.value().startsWith(u'#'))
                    return false;
        }
    }
    return !xml.hasError();
}

QString thumbnail(QByteArray bytes) {
    if (bytes.isEmpty())
        return {};
    QBuffer input(&bytes);
    input.open(QIODevice::ReadOnly);
    QImageReader reader(&input);
    const auto format = reader.format();
    if (format != "ico" && format != "png" && format != "jpeg" && format != "webp" && format != "gif" &&
        !(format == "svg" && selfContainedSvg(bytes)))
        return {};
    const QSize size = reader.size();
    if (size.isEmpty() || size.width() > 2048 || size.height() > 2048)
        return {};
    reader.setScaledSize(size.scaled(48, 48, Qt::KeepAspectRatio));
    auto image = reader.read();
    if (image.isNull())
        return {};
    QByteArray png;
    QBuffer out(&png);
    out.open(QIODevice::WriteOnly);
    if (!image.scaled(48, 48, Qt::KeepAspectRatio, Qt::SmoothTransformation).save(&out, "PNG"))
        return {};
    return QStringLiteral("data:image/png;base64,") + QString::fromLatin1(png.toBase64());
}

// 复用项目的 HTML 解析器，按 link 的 rel 标记识别图标，支持相对地址及 base。
QUrl declaredIcon(const QByteArray &html, QUrl base, const QUrl &site) {
    auto doc = gumbo_parse_with_options(&kGumboDefaultOptions, html.constData(), html.size());
    QUrl href;
    const auto &children = doc->root->v.element.children;
    for (unsigned i = 0; i < children.length; ++i) {
        auto *head = static_cast<GumboNode *>(children.data[i]);
        if (head->type != GUMBO_NODE_ELEMENT || head->v.element.tag != GUMBO_TAG_HEAD)
            continue;
        const auto &tags = head->v.element.children;
        for (unsigned j = 0; j < tags.length; ++j) {
            auto *node = static_cast<GumboNode *>(tags.data[j]);
            if (node->type != GUMBO_NODE_ELEMENT)
                continue;
            const auto &el = node->v.element;
            auto *link = gumbo_get_attribute(&el.attributes, "href");
            if (!link)
                continue;
            if (el.tag == GUMBO_TAG_BASE) {
                base = base.resolved(QUrl(QString::fromUtf8(link->value)));
                continue;
            }
            auto *rel = gumbo_get_attribute(&el.attributes, "rel");
            if (el.tag != GUMBO_TAG_LINK || !rel)
                continue;
            const auto tokens = QByteArray(rel->value).simplified().toLower().split(' ');
            if (!tokens.contains("icon") && !tokens.contains("apple-touch-icon"))
                continue;
            const auto candidate = base.resolved(QUrl(QString::fromUtf8(link->value))).adjusted(QUrl::RemoveFragment);
            if (candidate.adjusted(QUrl::RemovePath | QUrl::RemoveQuery) == site) {
                href = candidate;
                if (tokens.contains("icon"))
                    break;
            }
        }
    }
    gumbo_destroy_output(&kGumboDefaultOptions, doc);
    return href;
}
}

QUrl SiteIcons::origin(const QString &address) const {
    const QUrl url(QString::fromStdWString(pb::ui::loginWebsite(address.trimmed().toStdString())), QUrl::StrictMode);
    if (!url.isValid() || (url.scheme() != "https" && url.scheme() != "http") || url.host().isEmpty())
        return {};
    return url.adjusted(QUrl::RemoveUserInfo | QUrl::RemovePath | QUrl::RemoveQuery | QUrl::RemoveFragment);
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
            auto icon = thumbnail(std::move(data));
            if (!icon.isEmpty())
                return finish(site, icon);
            fetch(site.resolved(QUrl("/")), true, [this, site, standard](QByteArray page, QUrl base) {
                const auto link = page.isEmpty() ? QUrl{} : declaredIcon(page, base, site);
                if (link.isEmpty() || link == standard)
                    return finish(site, {});
                fetch(link, false, [this, site](QByteArray data, QUrl) { finish(site, thumbnail(std::move(data))); });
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
