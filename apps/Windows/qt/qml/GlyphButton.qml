// 图标按钮提供读屏名称；生成器的骰子单独矢量绘制，避免旧系统缺字。
import QtQuick
import QtQuick.Controls

ToolButton {
    id: button
    required property string label
    text: label
    property string glyph
    property url artwork
    property int glyphSize: UiGlyph.Action
    readonly property color ink: enabled ? palette.buttonText : palette.placeholderText
    property bool dice: false
    implicitWidth: 36
    implicitHeight: 36
    Accessible.name: label
    contentItem: Item {
        UiGlyph {
            anchors.centerIn: parent
            visible: !button.dice && !!button.glyph
            text: button.glyph
            font.pixelSize: button.glyphSize
            color: button.ink
        }
        UiSymbolImage {
            anchors.centerIn: parent
            source: button.artwork
            color: button.ink
        }
        Rectangle {
            visible: button.dice
            width: UiGlyph.Action
            height: UiGlyph.Action
            radius: 3
            anchors.centerIn: parent
            color: "transparent"
            border.width: 1.5
            border.color: button.ink
            Repeater {
                model: [[4, 4], [10, 4], [7, 7], [4, 10], [10, 10]]
                Rectangle {
                    required property var modelData
                    x: modelData[0]
                    y: modelData[1]
                    width: 2
                    height: 2
                    radius: 1
                    color: button.ink
                }
            }
        }
    }
}
