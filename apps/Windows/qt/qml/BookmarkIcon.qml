// 收藏夹行在图标未就绪或不可用时保留默认地球。
import QtQuick
import QtQuick.Controls

Item {
    id: badge
    required property string address
    property bool fetchIcon: true
    implicitWidth: 22
    implicitHeight: 22
    UiGlyph {
        anchors.centerIn: parent
        visible: icon.status !== Image.Ready
        text: "\uE774"
    }
    SiteIcon {
        id: icon
        address: badge.fetchIcon ? badge.address : ""
        anchors.centerIn: parent
        width: 18
        height: 18
    }
}
