// 首页居中显示独立密码生成器入口，沿用侧栏和密码输入框旁的骰子图标。
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Button {
    id: control
    text: qsTr("密码生成器")
    Accessible.name: text
    flat: true
    hoverEnabled: true
    implicitHeight: 38
    horizontalPadding: 14
    topInset: 0
    bottomInset: 0
    HoverHandler { cursorShape: Qt.PointingHandCursor }
    contentItem: RowLayout {
        spacing: 8
        Item { Layout.fillWidth: true }
        UiSymbolImage {
            source: "qrc:/icons/dice.svg"
            color: caption.color
        }
        Label {
            id: caption
            text: control.text
            font.pixelSize: 14
            font.weight: Font.Medium
            color: control.palette.window.hslLightness < 0.5 ? "#86dac7" : control.palette.accent
        }
        Item { Layout.fillWidth: true }
    }
    background: Rectangle {
        color: Qt.alpha(control.palette.accent, control.down ? 0.14 : control.hovered ? 0.08 : 0)
        radius: 8
    }
}
