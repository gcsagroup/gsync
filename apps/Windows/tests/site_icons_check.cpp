// 本地样本验证图标选择和缓存来源，避免将页面地址、凭据或站外链接发给下载器。
#include "site_icons.hpp"
#include "login_actions.hpp"
#include <QCoreApplication>
#include <iostream>

int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    SiteIcons icons;
    const QUrl site("https://icons.example");
    const QUrl page("https://icons.example:443/start/index.html");
    // 外层地址缺协议时补 HTTPS，查询中的跳转目标和账号样式文本都不能覆盖外层站点。
    if (pb::ui::loginWebsite("icons.example/go?next=https://other.example/@u:0") !=
            L"https://icons.example/go?next=https://other.example/@u:0" ||
        icons.origin("icons.example:65535/go?next=https://other.example") != QUrl("https://icons.example:65535") ||
        icons.origin("http://[::1]:8080/doc") != QUrl("http://[::1]:8080"))
        return 1;
    // 调用系统浏览器与提取图标来源必须共同拒绝坏端口、用户信息和非网页目标。
    for (auto invalid : {"https://icons.example:", "icons.example:0", "icons.example:65536", "icons.example:7x",
                         "https://[::1]:0", "https://[::1]extra", "https://@icons.example", "https://u:p@icons.example/",
                         "file:///C:/a", "ftp://icons.example", "C:\\local.html"}) {
        if (!pb::ui::loginWebsite(invalid).empty() || !icons.origin(QString::fromUtf8(invalid)).isEmpty()) {
            std::cerr << "接受了无效网页地址 " << invalid << '\n';
            return 1;
        }
    }
    if (icons.origin(page.toString()) != site ||
        icons.origin("http://icons.example:80/p") != QUrl("http://icons.example") ||
        icons.origin("https://icons.example:8443/p").port() != 8443)
        return 1;

    // 空链接和页面自身不能抢占有效候选，普通图标优先于触屏图标。
    auto select = [&](const QByteArray &html) { return SiteIcons::declaredIcon(html, page, site); };
    if (select("<link rel=icon href=' '><link rel=icon href='#top'><link rel=icon href='index.html'>"
               "<link rel=apple-touch-icon href='touch.png'><link rel='SHORTCUT icon' href='icon.png?v=1#x'>")
        != QUrl("https://icons.example/start/icon.png?v=1")) {
        std::cerr << "图标候选选择错误\n";
        return 1;
    }
    if (select("<base href='/first/'><base href='/second/'><link rel=icon href='x.png'>")
        != QUrl("https://icons.example/first/x.png"))
        return 1;
    if (!select("<base href='https://other.example/'><base href='https://icons.example/'>"
                "<link rel=icon href='x.png'><link rel=icon href='https://user@icons.example/x'>"
                "<link rel=icon href='https://icons.example:8443/x'>").isEmpty())
        return 1;
    return select("<link rel=apple-touch-icon href='https://icons.example:443/logo.png'>")
        == QUrl("https://icons.example/logo.png") ? 0 : 1;
}
