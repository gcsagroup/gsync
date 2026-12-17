// 客户端系统设置和服务设置共用启动开关。写入失败时保持登记前的状态。
import QtQuick
import QtQuick.Controls

Switch {
    objectName: "startupToggle"
    text: qsTr("开机启动")
    Accessible.name: qsTr("开机启动")
    checked: startup.enabled
    onToggled: {
        startup.setEnabled(checked);
        checked = Qt.binding(() => startup.enabled);
    }
    ToolTip.visible: hovered && !!text
    ToolTip.delay: 600
    ToolTip.text: qsTr("登录 Windows 后自动打开主窗口")
}
