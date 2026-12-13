// 弹层统一使用不透明表面与键盘焦点，确保 Esc 返回调用位置。
import QtQuick
import QtQuick.Controls

Dialog {
    id: popup
    focus: true
    property bool closeEnabled: true
    // 右上角采用 Windows 标题栏的命中范围和 ChromeClose 字形。关闭即取消，不能触发确认操作。
    header: Item {
        implicitWidth: heading.implicitWidth + heading.x + closeButton.width + 8
        implicitHeight: Math.max(48, heading.implicitHeight + 20)
        Label {
            id: heading
            anchors.left: parent.left
            anchors.leftMargin: Math.max(16, popup.leftPadding)
            anchors.right: closeButton.left
            anchors.rightMargin: 6
            anchors.bottom: parent.bottom
            text: popup.title
            textFormat: Text.PlainText
            elide: Text.ElideRight
            font.pixelSize: 20
            font.weight: Font.DemiBold
        }
        ToolButton {
            id: closeButton
            objectName: "dialogClose"
            anchors.top: parent.top
            anchors.right: parent.right
            anchors.topMargin: 1
            anchors.rightMargin: 1
            width: 46
            height: 32
            enabled: popup.closeEnabled
            Accessible.name: qsTr("关闭")
            contentItem: Text {
                text: "\uE8BB"
                font.family: "Segoe MDL2 Assets"
                font.pixelSize: 10
                horizontalAlignment: Text.AlignHCenter
                verticalAlignment: Text.AlignVCenter
                color: !closeButton.enabled ? popup.palette.placeholderText
                     : closeButton.hovered || closeButton.down ? "white" : popup.palette.windowText
            }
            background: Rectangle {
                topRightRadius: 8
                color: !closeButton.enabled ? "transparent" : closeButton.down ? "#b41c24"
                     : closeButton.hovered ? "#c42b1c" : "transparent"
            }
            onClicked: popup.reject()
        }
    }
    // 自绘背景不包含原生阴影贴图，无需为阴影向外扩展弹层边界。
    leftInset: 0
    rightInset: 0
    topInset: 0
    bottomInset: 0
    background: Rectangle {
        color: popup.palette.base
        radius: 9
        border.color: Qt.alpha(popup.palette.windowText, 0.18)
    }
}
