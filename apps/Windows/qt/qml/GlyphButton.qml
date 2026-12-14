// 图标按钮提供读屏名称，支持系统字形和内置的单色矢量资源。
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
    property bool compact: true
    implicitWidth: implicitHeight
    implicitHeight: compact ? UiSize.Compact : UiSize.Form
    topInset: 0
    bottomInset: 0
    Accessible.name: label
    contentItem: Item {
        UiGlyph {
            anchors.centerIn: parent
            visible: !!button.glyph
            text: button.glyph
            font.pixelSize: button.glyphSize
            color: button.ink
        }
        UiSymbolImage {
            anchors.centerIn: parent
            source: button.artwork
            color: button.ink
        }
    }
}
