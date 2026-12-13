// 首页入口共用相同的图标、文字和点击区域，卡片按所在行等宽分配。
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Button {
    id: action
    required property string glyph
    implicitHeight: 56
    horizontalPadding: 14
    topInset: 0
    bottomInset: 0
    contentItem: RowLayout {
        spacing: 11
        Rectangle {
            implicitWidth: 30
            implicitHeight: 30
            radius: 8
            color: Qt.tint(action.palette.base, Qt.alpha(action.palette.accent, 0.12))
            Text {
                anchors.centerIn: parent
                text: action.glyph
                font.family: "Segoe MDL2 Assets"
                font.pixelSize: 16
                color: action.palette.accent
            }
        }
        Label {
            Layout.fillWidth: true
            text: action.text
            font.pixelSize: 14
            font.weight: Font.DemiBold
            elide: Text.ElideRight
        }
        Text {
            text: "\uE76C"
            font.family: "Segoe MDL2 Assets"
            font.pixelSize: 11
            color: action.palette.placeholderText
        }
    }
    background: Rectangle {
        radius: 10
        color: Qt.tint(action.palette.base, Qt.alpha(action.palette.accent, action.down ? 0.13 : action.hovered ? 0.07 : 0.0))
        border.color: Qt.alpha(action.palette.text, 0.12)
    }
}
