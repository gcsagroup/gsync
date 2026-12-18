// 客户端的系统偏好立即生效，与保险库内容、解锁方式和服务端启动项相互独立。
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

FluentDialog {
    id: dialog
    objectName: "systemSettings"
    parent: Overlay.overlay
    anchors.centerIn: parent
    width: Math.min(420, parent.width - 32)
    title: qsTr("系统设置")
    modal: true
    closePolicy: Popup.CloseOnEscape
    topPadding: 12
    bottomPadding: 12
    // 每项只显示名称和开关，开关共用右侧一列。
    contentItem: GridLayout {
        columns: 2
        columnSpacing: 12
        rowSpacing: 10
        Label {
            Layout.fillWidth: true
            text: qsTr("开机启动")
            font.pixelSize: 14
        }
        StartupSwitch {
            Layout.alignment: Qt.AlignRight
            text: ""
        }
        Rectangle {
            Layout.columnSpan: 2
            Layout.fillWidth: true
            implicitHeight: 1
            color: Qt.alpha(dialog.palette.text, 0.09)
        }
        Label {
            Layout.fillWidth: true
            text: qsTr("关闭时最小化到托盘")
            font.pixelSize: 14
        }
        Switch {
            Layout.alignment: Qt.AlignRight
            objectName: "closeToTrayToggle"
            Accessible.name: qsTr("关闭时最小化到托盘")
            Accessible.description: trayAvailable ? "" : qsTr("当前系统托盘不可用")
            enabled: trayAvailable
            checked: startup.closeToTray
            onToggled: {
                startup.setCloseToTray(checked);
                checked = Qt.binding(() => startup.closeToTray);
            }
        }
    }
}
