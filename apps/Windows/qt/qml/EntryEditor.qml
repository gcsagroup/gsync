// 同一个编辑器处理新建与修改。草稿拥有原始版本号，确认生成只写入输入框。
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

ColumnLayout {
    id: editor
    required property var draft
    property bool login: draft.kind === "login"
    property bool folder: draft.kind === "folder"
    signal finished
    spacing: 8
    Label {
        text: (draft.id ? qsTr("编辑") : qsTr("新增")) + (login ? qsTr("密码") : folder ? qsTr("目录") : qsTr("收藏"))
        font.pixelSize: 23
        font.bold: true
        Layout.bottomMargin: 10
    }
    Label {
        text: qsTr("标题")
    }
    TextField {
        id: titleField
        enabled: !vault.pending
        objectName: "entryTitle"
        text: draft.title || ""
        Layout.fillWidth: true
        placeholderText: qsTr("请输入标题")
    }
    Label {
        visible: !editor.login
        text: qsTr("所属目录")
    }
    ComboBox {
        id: parentFolder
        visible: !editor.login
        enabled: !vault.pending
        Layout.fillWidth: true
        textRole: "title"
        valueRole: "id"
        model: editor.login ? [] : [
            {
                id: "",
                title: qsTr("根目录")
            }
        ].concat(vault.folders().filter(row => row.id !== draft.id))
        Component.onCompleted: currentIndex = Math.max(0, indexOfValue(draft.parent || ""))
    }
    Label {
        visible: !editor.folder
        text: qsTr("网址")
    }
    TextField {
        id: url
        enabled: !vault.pending
        visible: !editor.folder
        Layout.fillWidth: true
        text: draft.url || ""
        placeholderText: "https://example.com"
    }
    Label {
        visible: editor.login
        text: qsTr("用户名")
    }
    TextField {
        id: user
        enabled: !vault.pending
        visible: editor.login
        Layout.fillWidth: true
        text: draft.username || ""
        placeholderText: qsTr("请输入用户名")
    }
    Label {
        visible: editor.login
        text: qsTr("密码")
    }
    PasswordField {
        id: password
        objectName: "entryPassword"
        enabled: !vault.pending
        visible: editor.login
        Layout.fillWidth: true
        text: draft.password || ""
        generatorEnabled: true
        onGenerateRequested: generator.begin(true)
    }
    Label {
        text: qsTr("备注")
    }
    ScrollView {
        Layout.fillWidth: true
        Layout.preferredHeight: Math.max(58, Math.min(128, notes.contentHeight + 20))
        TextArea {
            id: notes
            enabled: !vault.pending
            text: draft.notes || ""
            placeholderText: qsTr("可填写备注")
            wrapMode: TextEdit.Wrap
        }
    }
    RowLayout {
        Layout.alignment: Qt.AlignRight
        Button {
            text: qsTr("取消")
            onClicked: {
                vault.discardDraft();
                vault.clearError();
                editor.finished();
            }
        }
        Button {
            objectName: "entrySave"
            text: vault.pending ? qsTr("核对保存") : qsTr("保存")
            highlighted: true
            onClicked: {
                let value = Object.assign({}, draft, {
                    title: titleField.text,
                    parent: editor.login ? "" : parentFolder.currentValue,
                    url: url.text,
                    username: user.text,
                    password: password.text,
                    notes: notes.text
                });
                if (vault.save(value))
                    editor.finished();
            }
        }
    }
    Generator {
        id: generator
        parent: Overlay.overlay
        onUsePassword: value => password.text = value
    }
}
