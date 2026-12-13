// 页脚只提交当前操作；标题栏关闭和 Esc 通过 Dialog 的拒绝路径退出。
import QtQuick
import QtQuick.Controls

FluentDialog {
    id: dialog
    property string confirmName: ""
    property string confirmText: qsTr("确认")
    property int confirmIcon: ActionButton.ConfirmIcon
    width: Math.min(380, parent.width - 32)
    footer: DialogButtonBox {
        alignment: Qt.AlignRight
        horizontalPadding: dialog.rightPadding
        topPadding: 0
        bottomPadding: dialog.padding
        background: Item {}
        DialogAction {
            objectName: dialog.confirmName
            text: dialog.confirmText
            actionIcon: dialog.confirmIcon
            highlighted: true
            DialogButtonBox.buttonRole: DialogButtonBox.AcceptRole
        }
    }
}
