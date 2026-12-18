// 登录条目的查看、新增和修改共用详情布局。字段草稿只在确认保存时交给会话。
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

ColumnLayout {
    id: pane
    objectName: "loginDetail"
    required property var entry
    required property bool editing
    required property bool trash
    readonly property int fieldInset: 16
    signal editRequested()
    signal removeRequested()
    signal finished(string savedId)
    enabled: !vault.busy
    spacing: 16

    function save() {
        // 使用进入编辑时的条目版本；其他设备的修改仍由保险库执行冲突检查。
        const draft = Object.assign({}, entry, {title: titleEditor.item.text});
        for (let i = 0; i < fields.count; ++i) {
            const row = fields.itemAt(i);
            draft[row.fieldKey] = row.editedText();
        }
        const changes = attachments.changes();
        if (changes.length && !vault.pending)
            vault.saveAttachments(entry.id || "", entry.revision || "", changes, draft);
        else if (vault.save(draft))
            finished(entry.id || "");
    }

    Connections {
        target: vault
        function onLoginDraftSaved(id) {
            if (pane.editing)
                pane.finished(id);
        }
    }

    RowLayout {
        id: heading
        objectName: "loginHeading"
        Layout.fillWidth: true
        Layout.minimumHeight: 48
        spacing: 8
        Rectangle {
            implicitWidth: UiSize.Form
            implicitHeight: UiSize.Form
            radius: 12
            readonly property bool loaded: siteIcon.status === Image.Ready
            readonly property color ink: palette.window.hslLightness < 0.5 ? "#86dac7" : palette.accent
            color: loaded ? Qt.alpha(palette.text, 0.045) : Qt.alpha(ink, 0.10)
            SiteIcon {
                id: siteIcon
                objectName: "loginSiteIcon"
                anchors.centerIn: parent
                width: 24
                height: width
                // 只用已保存的网址。新建草稿、输入中的网址和回收站不触发站点探测。
                address: !pane.trash && pane.entry.id ? pane.entry.url || "" : ""
            }
            UiSymbolImage {
                objectName: "loginKeyIcon"
                visible: !parent.loaded
                anchors.centerIn: parent
                width: 24
                height: width
                sourceSize: Qt.size(width, height)
                color: parent.ink
                source: "qrc:/icons/nav-key-filled.svg"
            }
        }
        Label {
            visible: !pane.editing
            Layout.fillWidth: true
            leftPadding: 6
            text: pane.entry.title || ""
            textFormat: Text.PlainText
            font.pixelSize: 23
            font.bold: true
            wrapMode: Text.Wrap
        }
        Loader {
            id: titleEditor
            Layout.fillWidth: true
            visible: active
            active: pane.editing
            sourceComponent: FormField {
                objectName: "entryTitle"
                enabled: !vault.pending
                leftPadding: 6
                font.pixelSize: 23
                font.bold: true
                text: pane.entry.title || ""
                Accessible.name: qsTr("标题")
                placeholderText: qsTr("请输入标题")
                background: Rectangle {
                    color: Qt.tint(palette.base, Qt.alpha(palette.accent, 0.025))
                    radius: 6
                }
            }
            onLoaded: item.forceActiveFocus()
        }
        ActionButton {
            objectName: "entryCancel"
            visible: pane.editing
            actionIcon: ActionButton.CancelIcon
            flat: true
            text: qsTr("取消")
            onClicked: {
                vault.discardDraft();
                vault.clearError();
                pane.finished("");
            }
        }
        ActionButton {
            objectName: "entrySave"
            visible: pane.editing
            highlighted: true
            actionIcon: vault.pending ? ActionButton.ConfirmIcon : ActionButton.SaveIcon
            text: vault.pending ? qsTr("核对保存") : qsTr("保存")
            onClicked: pane.save()
        }
        GlyphButton {
            objectName: "editLogin"
            visible: !pane.editing && !pane.trash && !!pane.entry.editable
            glyph: "\uE70F"
            label: qsTr("编辑")
            onClicked: pane.editRequested()
        }
        GlyphButton {
            visible: !pane.editing && !pane.trash
            objectName: "removeLogin"
            // 常驻操作与下方的打开、复制按钮共用两列。
            Layout.rightMargin: pane.fieldInset
            glyph: "\uE74D"
            label: qsTr("移到回收站")
            onClicked: pane.removeRequested()
        }
        ActionButton {
            visible: pane.trash
            actionIcon: ActionButton.RestoreIcon
            text: qsTr("恢复")
            onClicked: vault.itemAction(false, pane.entry.id, "recover")
        }
    }
    Rectangle {
        Layout.fillWidth: true
        implicitHeight: fieldGroup.implicitHeight + 28
        // 与工作区的浅色底板拉开层次，查看和编辑沿用同一块背景。
        color: Qt.tint(palette.base, Qt.alpha(palette.text, 0.028))
        radius: 12
        ColumnLayout {
            id: fieldGroup
            x: pane.fieldInset; y: 14; width: parent.width - 2 * pane.fieldInset
            spacing: 8
            Repeater {
                id: fields
                model: [
                    {key: "url", label: qsTr("网址"), hint: "https://example.com"},
                    {key: "username", label: qsTr("用户名"), hint: qsTr("请输入用户名")},
                    {key: "password", label: qsTr("密码"), hint: qsTr("请输入密码")},
                    {key: "notes", label: qsTr("备注"), hint: qsTr("可填写备注")}
                ]
                LoginFieldRow {
                    required property var modelData
                    fieldKey: modelData.key
                    caption: modelData.label
                    hint: modelData.hint
                    entry: pane.entry
                    editing: pane.editing
                    visible: editing || !!entry.editable || !!value
                    Layout.fillWidth: true
                }
            }
        }
    }
    EntryAttachments {
        id: attachments
        Layout.fillWidth: true
        entry: pane.entry
        editing: pane.editing
        trash: pane.trash
    }
}
