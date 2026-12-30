// 本地样本验证图标选择和缓存来源，避免将页面地址、凭据或站外链接发给下载器。
#include "site_icons.hpp"
#include <QCoreApplication>
#include <iostream>

int main(int argc, char **argv) {
    QCoreApplication app(argc, argv);
    SiteIcons icons;
    const QUrl site("https://icons.example");
    const QUrl page("https://icons.example:443/start/index.html");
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
