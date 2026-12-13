// 页脚只提交当前操作；标题栏关闭和 Esc 通过 Dialog 的拒绝路径退出。
import QtQuick
import QtQuick.Controls

FluentDialog {
    id: dialog
    property string confirmName: ""
    property string confirmText: qsTr("确认")
    property int confirmIcon: ActionButton.ConfirmIcon
    footer: DialogButtonBox {
        alignment: Qt.AlignRight
        horizontalPadding: 16
        verticalPadding: 8
        ActionButton {
            objectName: dialog.confirmName
            text: dialog.confirmText
            actionIcon: dialog.confirmIcon
            highlighted: true
            DialogButtonBox.buttonRole: DialogButtonBox.AcceptRole
        }
    }
}
