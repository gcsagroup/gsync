// 客户端与 WebDAV 共用一行标题区。系统管理拖动、贴靠和缩放，页面只提供自己的操作。
import QtQuick
import QtQuick.Controls

ApplicationWindow {
    id: frame
    property Component captionAction
    readonly property int captionHeight: 44
    readonly property int captionButtonWidth: 46
    readonly property real captionActionWidth: action.width
    property bool snapHovered: false
    font.family: "Microsoft YaHei UI"
    palette.accent: "#007665"
    flags: Qt.Window | Qt.FramelessWindowHint | Qt.WindowSystemMenuHint
           | Qt.WindowMinMaxButtonsHint | Qt.WindowCloseButtonHint
    Component.onCompleted: {
        systemUi.prepareDesktopWindow(frame);
        // 登录启动从第一帧保持隐藏，避免先弹出窗口再最小化的闪烁和抢焦点。
        if (!startup.hidden)
            show();
    }
    Connections {
        target: startup
        function onFailed(title, reason) {
            startupDialog.title = title;
            startupError.text = reason;
            startupDialog.open();
        }
    }
    FluentDialog {
        id: startupDialog
        parent: Overlay.overlay
        anchors.centerIn: parent
        modal: true
        width: 370
        contentItem: Label {
            id: startupError
            wrapMode: Text.Wrap
            textFormat: Text.PlainText
        }
    }
    menuBar: Item {
        objectName: "desktopCaption"
        visible: frame.visibility !== Window.FullScreen
        implicitHeight: visible ? frame.captionHeight : 0
        Row {
            anchors.left: parent.left
            anchors.leftMargin: 15
            anchors.verticalCenter: parent.verticalCenter
            spacing: 9
            AppIcon { width: 24; height: 24 }
            Label {
                objectName: "captionTitle"
                anchors.verticalCenter: parent.verticalCenter
                text: frame.title
                font.pixelSize: 14
                font.weight: Font.DemiBold
            }
        }
        Loader {
            id: action
            anchors.right: controls.left
            anchors.verticalCenter: parent.verticalCenter
            sourceComponent: frame.captionAction
        }
        Row {
            id: controls
            anchors.right: parent.right
            anchors.top: parent.top
            Repeater {
                model: 3
                ToolButton {
                    id: button
                    required property int index
                    objectName: ["windowMinimize", "windowMaximize", "windowClose"][index]
                    width: frame.captionButtonWidth
                    height: 32
                    hoverEnabled: true
                    readonly property bool hot: hovered || (index === 1 && frame.snapHovered)
                    Accessible.name: index === 0 ? qsTr("最小化") : index === 2 ? qsTr("关闭")
                        : frame.visibility === Window.Maximized ? qsTr("还原") : qsTr("最大化")
                    background: Rectangle {
                        color: button.index === 2 && button.hot ? (button.down ? "#b11e24" : "#c42b1c")
                             : Qt.alpha(button.palette.windowText, button.down ? 0.10 : button.hot ? 0.06 : 0)
                    }
                    contentItem: UiGlyph {
                        font.pixelSize: UiGlyph.Micro
                        text: button.index === 0 ? "\uE921" : button.index === 2 ? "\uE8BB"
                            : frame.visibility === Window.Maximized ? "\uE923" : "\uE922"
                        color: button.index === 2 && button.hot ? "white" : button.palette.windowText
                    }
                    onClicked: {
                        if (index === 0) frame.showMinimized();
                        else if (index === 2) frame.close();
                        else if (frame.visibility === Window.Maximized) frame.showNormal();
                        else frame.showMaximized();
                    }
                }
            }
        }
    }
}
