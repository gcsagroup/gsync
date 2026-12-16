// 二次确认统一使用「取消 / 确认」。调用方在标题中说明操作，正文固定目标和后果。
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

FluentDialog {
    id: dialog
    required property string subject
    required property string explanation
    required property string confirmName
    parent: Overlay.overlay
    anchors.centerIn: parent
    modal: true
    closePolicy: Popup.CloseOnEscape
    width: Math.min(420, parent.width - 32)
    topPadding: 20
    bottomPadding: 22
    onOpened: cancel.forceActiveFocus(Qt.OtherFocusReason)

    contentItem: RowLayout {
        spacing: 14
        Rectangle {
            Layout.alignment: Qt.AlignTop
            implicitWidth: 42
            implicitHeight: 42
            radius: 21
            color: Qt.alpha(warning.color, 0.12)
            UiGlyph {
                id: warning
                anchors.centerIn: parent
                text: "\uE7BA"
                font.pixelSize: UiGlyph.Feature
                color: dialog.palette.window.hslLightness < 0.5 ? "#ffc46a" : "#a35b00"
            }
        }
        ColumnLayout {
            Layout.fillWidth: true
            Layout.minimumWidth: 0
            spacing: 5
            // 书签标题和文件名来自外部，按纯文本展示，长名称不能把操作挤出弹窗。
            Label {
                objectName: "confirmationTarget"
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                text: dialog.subject
                textFormat: Text.PlainText
                font.pixelSize: 16
                font.weight: Font.DemiBold
                wrapMode: Text.Wrap
                maximumLineCount: 3
                elide: Text.ElideRight
            }
            Label {
                objectName: "confirmationEffect"
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                text: dialog.explanation
                textFormat: Text.PlainText
                font.pixelSize: 14
                color: Qt.alpha(dialog.palette.windowText, 0.75)
                wrapMode: Text.Wrap
            }
        }
    }
    footer: Item {
        implicitHeight: actions.implicitHeight + dialog.padding
        Row {
            id: actions
            anchors.right: parent.right
            anchors.rightMargin: dialog.rightPadding
            spacing: 10
            DialogAction {
                id: cancel
                objectName: "cancelRemoval"
                text: qsTr("取消")
                actionIcon: ActionButton.CancelIcon
                onClicked: dialog.reject()
                Keys.onReturnPressed: dialog.reject()
                Keys.onEnterPressed: dialog.reject()
            }
            DialogAction {
                objectName: dialog.confirmName
                text: qsTr("确认")
                actionIcon: ActionButton.ConfirmIcon
                highlighted: true
                palette.accent: "#c42b1c"
                onClicked: dialog.accept()
                Keys.onReturnPressed: dialog.accept()
                Keys.onEnterPressed: dialog.accept()
            }
        }
    }
}
