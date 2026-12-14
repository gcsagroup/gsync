// 首页入口和保险库表单共用的底板。阴影不占布局空间，交互状态由外层按钮传入。
import QtQuick

Item {
    id: card
    property bool hovered: false
    property bool pressed: false
    property int radius: 14
    Rectangle {
        anchors.fill: parent
        anchors.topMargin: 2
        anchors.bottomMargin: -2
        radius: card.radius
        color: Qt.alpha(card.palette.shadow, card.pressed ? 0 : 0.045)
    }
    Rectangle {
        anchors.fill: parent
        radius: card.radius
        color: Qt.tint(card.palette.base, Qt.alpha(card.palette.accent, card.pressed ? 0.1 : card.hovered ? 0.035 : 0))
        border.color: card.hovered ? Qt.alpha(card.palette.accent, 0.5) : Qt.alpha(card.palette.text, 0.1)
    }
}
