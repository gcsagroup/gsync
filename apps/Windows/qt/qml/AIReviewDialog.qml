// 只展示本次对话的阅读结果。关闭时保留勾选，提交时由保险库重新校验来源和目标修订。
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

BookmarkTaskDialog {
    id: dialog
    required property var report
    signal locate(string id)
    title: qsTr("整理结果")
    width: Math.min(754, parent.width - 40)
    closeEnabled: !vault.busy
    closePolicy: closeEnabled ? Popup.CloseOnEscape : Popup.NoAutoClose
    onClosed: if (vault.opened) vault.clearError()
    contentItem: ColumnLayout {
        spacing: 12
        AIReview {
            id: preview
            Layout.fillWidth: true
            Layout.fillHeight: true
            report: dialog.report
            enabled: !vault.busy
            onLocate: id => {
                dialog.close()
                dialog.locate(id)
            }
        }
        Label {
            Layout.fillWidth: true
            visible: !!text
            textFormat: Text.PlainText
            wrapMode: Text.Wrap
            color: "#b23d31"
            text: vault.error
        }
        Rectangle { Layout.fillWidth: true; implicitHeight: 1; color: Qt.alpha(palette.text, 0.10) }
        RowLayout {
            Layout.fillWidth: true
            Label {
                Layout.fillWidth: true
                color: Qt.alpha(palette.text, 0.72)
                text: qsTr("已选移动 %1 项").arg(preview.selected.length)
            }
            DialogAction {
                objectName: "aiApply"
                enabled: !vault.busy && preview.selected.length > 0 && preview.selected.every(e => e.destination || e.newFolder.trim())
                highlighted: true
                actionIcon: ActionButton.ConfirmIcon
                text: qsTr("应用分类")
                onClicked: vault.applyBookmarkMoves(preview.selected)
            }
        }
    }
}
