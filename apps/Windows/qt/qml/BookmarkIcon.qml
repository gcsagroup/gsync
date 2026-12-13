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
    Label {
        anchors.centerIn: parent
        visible: !badge.thumbnail
        font.family: "Segoe MDL2 Assets"
        font.pixelSize: 17
        text: "\uE774"
        color: Qt.alpha(palette.text, 0.65)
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
