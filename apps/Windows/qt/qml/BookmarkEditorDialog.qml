// 添加与编辑共用表单。保存时只覆盖展示的字段，并携带打开时的修订号以检测同步冲突。
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

FluentDialog {
    id: dialog
    objectName: "bookmarkEditorDialog"
    property var original: ({})
    readonly property bool folder: original.kind === "folder"
    readonly property bool editing: !!original.id
    signal created(string directory)
    parent: Overlay.overlay
    anchors.centerIn: parent
    width: Math.min(448, parent.width - 48)
    modal: true
    popupType: Popup.Item
    closePolicy: Popup.CloseOnEscape
    title: folder ? (editing ? qsTr("编辑文件夹") : qsTr("添加文件夹"))
                  : (editing ? qsTr("编辑书签") : qsTr("添加书签"))

    function begin(entry) {
        original = entry;
        nameField.text = entry.title || "";
        address.text = entry.url || "";
        vault.clearError();
        open();
    }
    function submit() {
        if (!saveButton.enabled)
            return;
        const url = folder ? "" : address.text.trim();
        const value = Object.assign({}, original, {title: nameField.text.trim() || url, url: url});
        if (vault.save(value)) {
            close();
            if (!value.id)
                created(value.parent);
        }
    }
    onOpened: nameField.forceActiveFocus()
    onAboutToHide: {
        vault.discardDraft();
        vault.clearError();
    }
    onClosed: {
        original = ({});
        nameField.clear();
        address.clear();
    }
    contentItem: ColumnLayout {
        spacing: 7
        Label { text: qsTr("名称") }
        FormField {
            id: nameField
            objectName: "bookmarkName"
            Accessible.name: qsTr("名称")
            Layout.fillWidth: true
            enabled: !vault.pending
            placeholderText: dialog.folder ? qsTr("文件夹名称") : qsTr("书签名称")
            onAccepted: dialog.folder ? dialog.submit() : address.forceActiveFocus()
        }
        Label {
            visible: !dialog.folder
            Layout.topMargin: 6
            text: qsTr("网址")
        }
        FormField {
            id: address
            objectName: "bookmarkUrl"
            Accessible.name: qsTr("网址")
            visible: !dialog.folder
            enabled: !vault.pending
            Layout.fillWidth: true
            placeholderText: "https://example.com"
            onAccepted: dialog.submit()
        }
        RowLayout {
            // 收录过分析的收藏才展示依据。长引文只在本区滚动，操作按钮始终可见。
            visible: !!dialog.original.analysis
            Layout.fillWidth: true
            BoundedScrollView {
                id: evidenceScroll
                Layout.fillWidth: true
                Layout.preferredHeight: Math.min(158, evidence.implicitHeight)
                clip: true
                contentWidth: availableWidth
                BookmarkAnalysis {
                    id: evidence
                    width: evidenceScroll.availableWidth - 12
                    analysis: dialog.original.analysis
                    onAnalysisChanged: expanded = false
                }
            }
        }
        RowLayout {
            Layout.fillWidth: true
            Layout.topMargin: 12
            spacing: 8
            Label {
                Layout.fillWidth: true
                text: vault.error
                textFormat: Text.PlainText
                wrapMode: Text.Wrap
                color: "#b23d31"
            }
            DialogAction {
                id: saveButton
                objectName: "bookmarkSave"
                actionIcon: ActionButton.ConfirmIcon
                text: vault.pending ? qsTr("核对保存") : dialog.editing ? qsTr("保存修改")
                                   : dialog.folder ? qsTr("添加文件夹") : qsTr("添加书签")
                // 旧版允许只记录名称；已有无网址书签仍然可以改名。
                enabled: !vault.busy && (dialog.folder ? !!nameField.text.trim() : !!address.text.trim()
                                         || (dialog.editing && !dialog.original.url && !!nameField.text.trim()))
                highlighted: true
                onClicked: dialog.submit()
            }
        }
    }
}
