// 勾选标记只跟随已提交的选项，鼠标经过和方向键移动仅改变候选行底色。
import QtQuick
import QtQuick.Controls

ItemDelegate {
    id: option
    required property bool selected
    readonly property color accent: palette.window.hslLightness < 0.5 ? "#86dac7" : palette.accent
    width: ListView.view.width
    height: UiSize.Compact
    leftPadding: 9; rightPadding: 38; topPadding: 0; bottomPadding: 0
    leftInset: 0; rightInset: 0; topInset: 1; bottomInset: 1
    hoverEnabled: true
    Accessible.selected: selected
    contentItem: Text {
        text: option.text
        textFormat: Text.PlainText
        color: option.selected ? option.accent : option.palette.text
        font.pixelSize: 14
        font.weight: option.selected ? Font.DemiBold : Font.Normal
        elide: Text.ElideMiddle
        verticalAlignment: Text.AlignVCenter
    }
    UiGlyph {
        objectName: "choiceCheck"
        anchors.right: parent.right
        anchors.rightMargin: 14
        anchors.verticalCenter: parent.verticalCenter
        visible: option.selected
        color: option.accent
        text: "\uE73E"
        font.pixelSize: UiGlyph.Indicator
    }
    background: Rectangle {
        radius: 6
        color: option.selected ? Qt.alpha(option.accent, option.down ? 0.19 : 0.11)
             : Qt.alpha(option.palette.text, option.down ? 0.10 : option.hovered || option.highlighted ? 0.055 : 0)
    }
}
