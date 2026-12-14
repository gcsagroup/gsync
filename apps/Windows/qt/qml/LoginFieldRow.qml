// 查看和编辑共用标签列和行高。编辑控件随草稿销毁，避免把明文或撤销记录带到下一条。
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

RowLayout {
    id: row
    required property string fieldKey
    required property string caption
    required property string hint
    required property var entry
    required property bool editing
    readonly property string value: entry[fieldKey] || ""
    readonly property bool notes: fieldKey === "notes"
    property bool revealed: false
    spacing: 8
    Layout.minimumHeight: UiSize.Form

    // 仅在编辑状态保存时读取；空字符串也是对已有字段的有效修改。
    function editedText() { return editor.item.text; }

    onEditingChanged: revealed = false
    onEntryChanged: revealed = false
    Connections {
        target: row.Window.window
        function onActiveChanged() {
            if (!row.Window.window.active)
                row.revealed = false;
        }
    }
    component FieldSurface: Rectangle {
        radius: 6
        color: Qt.tint(palette.base, Qt.alpha(palette.text, 0.045))
    }
    Label {
        objectName: "loginCaption-" + row.fieldKey
        Layout.preferredWidth: 52
        Layout.alignment: row.notes ? Qt.AlignTop : Qt.AlignVCenter
        topPadding: row.notes ? 10 : 0
        text: row.caption
        opacity: 0.72
    }
    Label {
        objectName: "loginValue-" + row.fieldKey
        visible: !row.editing
        Layout.fillWidth: true
        Layout.minimumWidth: 0
        Layout.alignment: row.notes ? Qt.AlignTop : Qt.AlignVCenter
        leftPadding: 10
        topPadding: row.notes ? 10 : 0
        textFormat: Text.PlainText
        text: !row.value ? "—" : row.fieldKey === "password" && !row.revealed ? "••••••••" : row.value
        opacity: row.value ? 1 : 0.55
        wrapMode: Text.WrapAnywhere
    }
    Loader {
        id: editor
        Layout.fillWidth: true
        Layout.minimumWidth: 0
        Layout.alignment: row.notes ? Qt.AlignTop : Qt.AlignVCenter
        active: row.editing
        visible: active
        enabled: !vault.pending
        sourceComponent: row.notes ? noteInput : row.fieldKey === "password" ? secretInput : lineInput
    }
    GlyphButton {
        visible: !row.editing && !!row.value && row.fieldKey === "url"
        objectName: "openLoginWebsite"
        artwork: "qrc:/icons/external-link.svg"
        label: qsTr("打开网页")
        onClicked: systemUi.openWeb(row.value)
    }
    GlyphButton {
        visible: !row.editing && !!row.value && row.fieldKey === "password"
        glyph: row.revealed ? "\uED1A" : "\uE7B3"
        label: row.revealed ? qsTr("隐藏密码") : qsTr("显示密码")
        onClicked: row.revealed = !row.revealed
    }
    GlyphButton {
        objectName: "copyLogin-" + row.fieldKey
        visible: !row.editing && !row.notes && !!row.value
        glyph: "\uE8C8"
        label: qsTr("复制") + row.caption
        onClicked: systemUi.copy(row.value)
    }
    Component {
        id: lineInput
        FormField {
            objectName: "entry-" + row.fieldKey
            Accessible.name: row.caption
            leftPadding: 10
            text: row.value
            placeholderText: row.hint
            background: FieldSurface {}
        }
    }
    Component {
        id: secretInput
        PasswordField {
            id: secret
            objectName: "entryPassword"
            Accessible.name: row.caption
            leftPadding: 10
            text: row.value
            generatorEnabled: true
            background: FieldSurface {}
            onGenerateRequested: generator.begin(true)
            Generator {
                id: generator
                parent: Overlay.overlay
                onUsePassword: value => secret.text = value
            }
        }
    }
    Component {
        id: noteInput
        TextArea {
            id: note
            objectName: "entry-notes"
            Accessible.name: row.caption
            text: row.value
            placeholderText: row.hint
            background: FieldSurface {}
            textFormat: TextEdit.PlainText
            wrapMode: TextEdit.Wrap
            // Fluent 默认垂直居中且分别设置四边内距，短备注也应从标签首行开始。
            verticalAlignment: TextEdit.AlignTop
            topPadding: 10
            bottomPadding: 10
            leftPadding: 10
            rightPadding: 10
            font.pixelSize: 14
            implicitHeight: Math.max(72, contentHeight + topPadding + bottomPadding)
        }
    }
}
