// 异步结果只更新仍指向同一站点的条目；切换或解锁保险库时不沿用旧图标。
import QtQuick
import QtQuick.Controls

Item {
    id: badge
    objectName: "siteIcon"
    required property string address
    property bool fetchIcon: true
    readonly property url site: visible && fetchIcon && vault.opened ? vault.siteIcons.origin(address) : ""
    property string thumbnail: ""
    onSiteChanged: thumbnail = site.toString() ? vault.siteIcons.lookup(site) : ""
    implicitWidth: 22
    implicitHeight: 22
    Connections {
        target: vault.siteIcons
        function onReady(origin, image) {
            if (badge.site.toString() === origin.toString())
                badge.thumbnail = image;
        }
    }
    UiGlyph {
        anchors.centerIn: parent
        visible: !badge.thumbnail
        text: "\uE774"
    }
    Image {
        anchors.centerIn: parent
        width: 18
        height: 18
        fillMode: Image.PreserveAspectFit
        cache: false
        source: badge.thumbnail
    }
}
