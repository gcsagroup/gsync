#pragma once
// 收藏和登录条目的网址只用来确定站点来源。图标缓存限于解锁会话，不写入保险库或磁盘。
#include <QCache>
#include <QNetworkAccessManager>
#include <QQueue>
#include <QSet>
#include <QUrl>
#include <functional>

class SiteIcons final : public QObject {
    Q_OBJECT
  public:
    ~SiteIcons() override { clear(); }
    // 排除带凭据的网址，去掉路径和参数，避免读取图标时重放收藏的完整网址。
    Q_INVOKABLE QUrl origin(const QString &address) const;
    // 只解析内存中的首页前缀。按最终页面地址解析相对路径，返回与 origin 结果同源的图标或空值。
    static QUrl declaredIcon(const QByteArray &html, const QUrl &page, const QUrl &site);
    // 未命中时合并同来源请求，异步完成通过 ready 通知可见条目。
    Q_INVOKABLE QString lookup(const QUrl &site);
    void clear();
  Q_SIGNALS:
    void ready(QUrl site, QString image);
  private:
    using Received = std::function<void(QByteArray, QUrl)>;
    void pump();
    void fetch(const QUrl &url, bool html, Received received);
    void finish(const QUrl &site, QString image);
    QNetworkAccessManager network_;
    QCache<QUrl, QString> cache_{512};
    QSet<QUrl> pending_;
    QQueue<QUrl> queue_;
    QSet<QNetworkReply *> replies_;
    int active_{};
};
