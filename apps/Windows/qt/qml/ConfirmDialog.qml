// Windows 确认弹窗统一使用图标按钮。标准按钮角色负责确认、取消与键盘事件的分发。
import QtQuick
import QtQuick.Controls

FluentDialog {
    id: dialog
    property string confirmName: ""
    property string confirmText: qsTr("确认")
    property int confirmIcon: ActionButton.ConfirmIcon
    footer: DialogButtonBox {
        // 与就地表单相同，取消在前，提交在后。按钮角色继续处理键盘确认。
        buttonLayout: DialogButtonBox.MacLayout
        alignment: Qt.AlignRight
        horizontalPadding: 16
        verticalPadding: 8
        spacing: 8
        ActionButton {
            text: qsTr("取消")
            actionIcon: ActionButton.CancelIcon
            DialogButtonBox.buttonRole: DialogButtonBox.RejectRole
        }
        ActionButton {
            objectName: dialog.confirmName
            text: dialog.confirmText
            actionIcon: dialog.confirmIcon
            highlighted: true
            DialogButtonBox.buttonRole: DialogButtonBox.AcceptRole
        }
    }
}
