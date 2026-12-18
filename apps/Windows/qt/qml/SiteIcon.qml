// 只向已保存网址的站点请求图标，异步结果必须匹配当前来源。隐藏或锁定后清空缩略图。
import QtQuick

Image {
    id: icon
    objectName: "siteIcon"
    required property string address
    readonly property url site: visible && address && vault.opened ? vault.siteIcons.origin(address) : ""
    property string thumbnail: ""
    onSiteChanged: thumbnail = site.toString() ? vault.siteIcons.lookup(site) : ""
    fillMode: Image.PreserveAspectFit
    source: thumbnail
    cache: false
    Accessible.ignored: true
    Connections {
        target: vault.siteIcons
        function onReady(origin, image) {
            if (icon.site.toString() === origin.toString())
                icon.thumbnail = image
        }
    }
}
