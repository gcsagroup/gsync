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
    property string confirming: ""
    spacing: 2

    function refresh() {
        confirming = "";
        rows = stored.slice();
    }
    // 先移除再添加，满额条目替换附件时也能在一次修订内完成。
    function changes() {
        const removed = stored.filter(old => !rows.some(row => row.id === old.id));
        return removed.map(row => ({id: row.id, source: ""}))
                      .concat(rows.filter(row => !!row.source).map(row => ({id: row.id, source: row.source})));
    }
    function choose(index) {
        const owner = entryId, version = revision;
        const name = index < 0 ? qsTr("添加附件") : qsTr("替换附件");
        const file = systemUi.chooseFile(false, name, "*");
        if (!file || !vault.opened || entryId !== owner || revision !== version)
            return;
        const change = {id: index < 0 ? "" : rows[index].id, source: file};
        if (!editing) {
            vault.saveAttachments(owner, version, [change], {});
            return;
        }
        const next = rows.slice();
        const row = Object.assign({name: file.split(/[\\/]/).pop()}, change);
        if (index < 0)
            next.push(row);
        else
            next[index] = row;
        rows = next;
    }
    function removeFile(index) {
        const file = rows[index];
        confirming = "";
        if (editing)
            rows = rows.filter((_, i) => i !== index);
        else
            vault.saveAttachments(entryId, revision, [{id: file.id, source: ""}], {});
    }
    function exportFile(file) {
        const owner = entryId, version = revision;
        const destination = systemUi.chooseFile(true, qsTr("导出附件"), "*", file.name.split(/[\\/]/).pop());
        if (destination && vault.opened && entryId === owner && revision === version)
            vault.exportAttachment(owner, file.id, destination);
    }
    // 每次加载或退出编辑均按当前条目重取；后台同步不能覆盖正在编辑的附件草稿。
    onStoredChanged: refresh()
    onEditingChanged: refresh()
    Component.onCompleted: refresh()
    Rectangle {
        Layout.fillWidth: true
        Layout.topMargin: 6
        implicitHeight: 1
        color: Qt.alpha(palette.text, 0.12)
    }
    RowLayout {
        Layout.fillWidth: true
        Layout.minimumHeight: 40
        Label {
            text: qsTr("附件")
            Layout.fillWidth: true
            font.weight: Font.DemiBold
        }
        GlyphButton {
            objectName: "addLoginAttachment"
            visible: !parts.trash
            enabled: !vault.busy && !vault.pending
            glyph: "\uE710"
            label: qsTr("添加附件")
            onClicked: parts.choose(-1)
        }
    }
    Label {
        visible: !parts.rows.length
        text: qsTr("暂无附件")
        opacity: 0.62
        leftPadding: 2
    }
    Repeater {
        model: parts.rows
        RowLayout {
            id: fileRow
            required property int index
            required property var modelData
            readonly property bool confirming: !!modelData.id && modelData.id === parts.confirming
            Layout.fillWidth: true
            enabled: !vault.busy && !vault.pending
            spacing: 3
            Label {
                Layout.leftMargin: 2
                Layout.rightMargin: 6
                text: "\uE723"
                font.family: "Segoe MDL2 Assets"
                opacity: 0.65
            }
            Label {
                objectName: "attachmentName-" + fileRow.index
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                text: fileRow.confirming ? qsTr("删除「%1」？").arg(fileRow.modelData.name) : fileRow.modelData.name
                textFormat: Text.PlainText
                elide: Text.ElideMiddle
            }
            GlyphButton {
                visible: !parts.trash
                enabled: !fileRow.confirming
                objectName: "replaceAttachment-" + fileRow.index
                glyph: "\uE895"
                label: qsTr("替换附件")
                onClicked: parts.choose(fileRow.index)
            }
            GlyphButton {
                visible: fileRow.confirming || (!!fileRow.modelData.id && !fileRow.modelData.source)
                objectName: fileRow.confirming ? "confirmRemoveAttachment" : "exportAttachment-" + fileRow.index
                glyph: fileRow.confirming ? "\uE73E" : "\uE896"
                label: fileRow.confirming ? qsTr("确认删除附件") : qsTr("导出附件")
                onClicked: {
                    if (fileRow.confirming)
                        parts.removeFile(fileRow.index);
                    else
                        parts.exportFile(fileRow.modelData);
                }
            }
            GlyphButton {
                visible: !parts.trash
                objectName: fileRow.confirming ? "cancelRemoveAttachment" : "removeAttachment-" + fileRow.index
                glyph: fileRow.confirming ? "\uE711" : "\uE74D"
                label: fileRow.confirming ? qsTr("取消删除") : qsTr("删除附件")
                onClicked: {
                    if (fileRow.confirming)
                        parts.confirming = "";
                    else if (parts.editing)
                        parts.removeFile(fileRow.index);
                    else
                        parts.confirming = fileRow.modelData.id;
                }
            }
        }
    }
}
