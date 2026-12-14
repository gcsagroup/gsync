// 详情直接展示附件。查看时独立提交，编辑时仅暂存路径与身份，随草稿保存或取消。
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

ColumnLayout {
    id: parts
    objectName: "loginAttachments"
    required property var entry
    required property bool editing
    required property bool trash
    readonly property string entryId: entry.id || ""
    readonly property string revision: entry.revision || ""
    readonly property var stored: entry.attachments || []
    property var rows: []
    readonly property int tileSize: 108
    visible: !trash || rows.length > 0

    function refresh() {
        if (removal && removal.visible) removal.reject();
        rows = stored.slice();
    }
    // 先移除再添加，满额条目也能在同一次保存中腾出空间。
    function changes() {
        const removed = stored.filter(old => !rows.some(row => row.id === old.id));
        return removed.map(row => ({id: row.id, source: ""}))
                      .concat(rows.filter(row => !!row.source).map(row => ({id: row.id, source: row.source})));
    }
    function addFile() {
        const owner = entryId, version = revision, wasEditing = editing;
        const file = systemUi.chooseFile(false, qsTr("添加附件"), "*");
        if (!file || !vault.opened || entryId !== owner || revision !== version || wasEditing !== editing)
            return;
        const change = {id: "", source: file};
        if (!editing) {
            vault.saveAttachments(owner, version, [change], {});
            return;
        }
        rows = rows.concat([Object.assign({name: file.split(/[\\/]/).pop()}, change)]);
    }
    // 弹窗固定条目修订和具体行对象；两个未保存的同名文件也能分别确认。
    function requestRemoval(index) {
        if (trash || vault.busy || vault.pending || !rows[index]) return;
        removal.target = {owner: entryId, version: revision, draft: editing, file: rows[index]};
        removal.open();
    }
    function acceptRemoval(target) {
        if (!target || !vault.opened || vault.busy || vault.pending || trash || entryId !== target.owner
                || revision !== target.version || editing !== target.draft || !rows.includes(target.file)) return;
        if (editing)
            rows = rows.filter(row => row !== target.file);
        else
            vault.saveAttachments(target.owner, target.version, [{id: target.file.id, source: ""}], {});
    }
    function exportFile(file) {
        const owner = entryId, version = revision;
        const destination = systemUi.chooseFile(true, qsTr("下载附件"), "*", file.name.split(/[\\/]/).pop());
        if (destination && vault.opened && entryId === owner && revision === version)
            vault.exportAttachment(owner, file.id, destination);
    }
    // 每次加载或退出编辑均按当前条目重取；后台同步不能覆盖正在编辑的附件草稿。
    onStoredChanged: refresh()
    onEditingChanged: refresh()
    Component.onCompleted: refresh()
    Flow {
        Layout.fillWidth: true
        spacing: 10
        Repeater {
            model: parts.rows
            AttachmentTile {
                required property int index
                required property var modelData
                width: parts.tileSize; height: width
                file: modelData
                owner: parts.entryId
                position: index
                readOnly: parts.trash
                enabled: !vault.busy && !vault.pending
                onExportRequested: parts.exportFile(modelData)
                onRemoveRequested: parts.requestRemoval(index)
            }
        }
        Button {
            id: add
            objectName: "addLoginAttachment"
            width: parts.tileSize; height: width
            visible: !parts.trash
            enabled: !vault.busy && !vault.pending
            text: qsTr("添加附件")
            leftPadding: 0; rightPadding: 0; topPadding: 0; bottomPadding: 0
            topInset: 0; bottomInset: 0; leftInset: 0; rightInset: 0
            Accessible.name: text
            contentItem: Item {
                Column {
                    anchors.centerIn: parent
                    spacing: 6
                    Label {
                        anchors.horizontalCenter: parent.horizontalCenter
                        font.family: "Segoe MDL2 Assets"
                        font.pixelSize: 21
                        color: add.palette.accent
                        text: "\uE710"
                        Accessible.ignored: true
                    }
                    Label {
                        objectName: "attachmentAddCaption"
                        font.pixelSize: 13
                        color: add.palette.accent
                        text: add.text
                        Accessible.ignored: true
                    }
                }
            }
            background: Rectangle {
                radius: 10
                color: Qt.alpha(palette.accent, add.down ? 0.14 : add.hovered ? 0.10 : 0.06)
            }
            onClicked: parts.addFile()
        }
    }
    ConfirmDialog {
        id: removal
        objectName: "removeAttachmentDialog"
        parent: Overlay.overlay
        anchors.centerIn: parent
        modal: true
        property var target: null
        title: qsTr("删除附件？")
        confirmText: qsTr("删除附件")
        confirmIcon: ActionButton.CancelIcon
        confirmName: "confirmRemoveAttachment"
        Label {
            objectName: "removeAttachmentName"
            text: removal.target?.file.name || ""
            textFormat: Text.PlainText
            wrapMode: Text.WrapAnywhere
        }
        onAccepted: { parts.acceptRemoval(target); target = null }
        onRejected: target = null
    }
}
