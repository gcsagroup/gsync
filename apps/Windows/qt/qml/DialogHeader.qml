// 应用弹窗共用单行标题栏。独立窗口可从标题拖动，关闭按钮单独接收鼠标和键盘事件。
import QtQuick
import QtQuick.Controls

Item {
    id: bar
    required property string title
    property int inset: 20
    property bool closeEnabled: true
    property bool movable: false
    signal closeRequested()
    implicitHeight: Math.max(48, heading.implicitHeight + 18)
    implicitWidth: inset + heading.implicitWidth + 12 + closeButton.width

    Label {
        id: heading
        objectName: "dialogHeading"
        anchors.left: parent.left
        anchors.leftMargin: bar.inset
        anchors.right: closeButton.left
        anchors.rightMargin: 12
        anchors.verticalCenter: parent.verticalCenter
        text: bar.title
        textFormat: Text.PlainText
        elide: Text.ElideRight
        font.pixelSize: 18
        font.weight: Font.DemiBold
    }
    MouseArea {
        anchors.fill: parent
        anchors.rightMargin: closeButton.width + 1
        enabled: bar.movable
        onPressed: bar.Window.window.startSystemMove()
    }
    ToolButton {
        id: closeButton
        objectName: "dialogClose"
        anchors.top: parent.top
        anchors.right: parent.right
        anchors.margins: 1
        width: 46
        height: parent.height - 2
        enabled: bar.closeEnabled
        Accessible.name: qsTr("关闭")
        contentItem: Text {
            text: "\uE8BB"
            font.family: "Segoe MDL2 Assets"
            font.pixelSize: 10
            horizontalAlignment: Text.AlignHCenter
            verticalAlignment: Text.AlignVCenter
            color: !closeButton.enabled ? closeButton.palette.placeholderText
                 : closeButton.hovered || closeButton.down ? "white" : closeButton.palette.windowText
        }
        background: Rectangle {
            topRightRadius: 8
            color: !closeButton.enabled ? "transparent" : closeButton.down ? "#b41c24"
                 : closeButton.hovered ? "#c42b1c" : "transparent"
        }
        onClicked: bar.closeRequested()
    }
    Rectangle {
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        anchors.leftMargin: 1
        anchors.rightMargin: 1
        height: 1
        color: Qt.alpha(closeButton.palette.windowText, 0.09)
    }
}
