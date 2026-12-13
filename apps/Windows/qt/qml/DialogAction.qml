// 弹窗操作将动词与图标一起显示；读屏只朗读按钮自身的名称，沿用标准按钮的触发行为。
import QtQuick
import QtQuick.Controls

ActionButton {
    id: button
    display: AbstractButton.TextBesideIcon
    horizontalPadding: 14
    implicitHeight: 36
    implicitWidth: Math.max(80, implicitContentWidth + leftPadding + rightPadding)
    contentItem: Item {
        implicitWidth: glyph.implicitWidth + actions.spacing + label.implicitWidth
        implicitHeight: Math.max(glyph.implicitHeight, label.implicitHeight)
        Row {
            id: actions
            anchors.centerIn: parent
            spacing: 8
            Text {
                id: glyph
                objectName: "dialogActionIcon"
                anchors.verticalCenter: parent.verticalCenter
                text: String.fromCharCode(button.actionIcon)
                font.family: "Segoe MDL2 Assets"
                font.pixelSize: 15
                color: label.color
                Accessible.ignored: true
            }
            Text {
                id: label
                objectName: "dialogActionLabel"
                anchors.verticalCenter: parent.verticalCenter
                text: button.text
                textFormat: Text.PlainText
                font: button.font
                color: !button.enabled ? button.palette.placeholderText
                     : button.highlighted ? "white" : button.palette.buttonText
                Accessible.ignored: true
            }
        }
    }
}
