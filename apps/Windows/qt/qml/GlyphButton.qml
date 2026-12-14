// 图标按钮提供读屏名称；生成器的骰子单独矢量绘制，避免旧系统缺字。
import QtQuick
import QtQuick.Controls

ToolButton {
    id: button
    required property string label
    property string glyph
    property int glyphSize: 16
    property bool dice: false
    implicitWidth: 36
    implicitHeight: 36
    Accessible.name: label
    contentItem: Item {
        Text {
            anchors.centerIn: parent
            visible: !button.dice
            text: button.glyph
            font.family: "Segoe MDL2 Assets"
            font.pixelSize: button.glyphSize
            color: button.enabled ? button.palette.buttonText : button.palette.placeholderText
        }
        Rectangle {
            visible: button.dice
            width: 16
            height: 16
            radius: 3
            anchors.centerIn: parent
            color: "transparent"
            border.width: 1.5
            border.color: button.palette.buttonText
            Repeater {
                model: [[4, 4], [10, 4], [7, 7], [4, 10], [10, 10]]
                Rectangle {
                    required property var modelData
                    x: modelData[0]
                    y: modelData[1]
                    width: 2
                    height: 2
                    radius: 1
                    color: button.palette.buttonText
                }
            }
        }
    }
}
