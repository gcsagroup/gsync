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
    topPadding: 16
    bottomPadding: 16
    component SettingText: ColumnLayout {
        required property string title
        required property string detail
        Layout.fillWidth: true
        spacing: 4
        Label {
            text: parent.title
            font.pixelSize: 14
        }
        Label {
            text: parent.detail
            color: Qt.alpha(dialog.palette.text, 0.68)
            font.pixelSize: 12
        }
    }
    // 开关共用一列，不随每行的说明文字长度移动。
    contentItem: GridLayout {
        columns: 2
        columnSpacing: 12
        rowSpacing: 14
        SettingText {
            title: qsTr("开机启动")
            detail: qsTr("登录 Windows 后显示主窗口")
        }
        StartupSwitch { text: "" }
        Rectangle {
            Layout.columnSpan: 2
            Layout.fillWidth: true
            implicitHeight: 1
            color: Qt.alpha(dialog.palette.text, 0.09)
        }
        SettingText {
            title: qsTr("关闭时最小化到托盘")
            detail: trayAvailable ? qsTr("收进托盘时自动锁定保险库") : qsTr("当前系统托盘不可用")
        }
        Switch {
            objectName: "closeToTrayToggle"
            Accessible.name: qsTr("关闭时最小化到托盘")
            enabled: trayAvailable
            checked: startup.closeToTray
            onToggled: {
                startup.setCloseToTray(checked);
                checked = Qt.binding(() => startup.closeToTray);
            }
        }
    }
}
