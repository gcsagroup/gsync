// 列表与详情共用选中身份；修改和回收操作始终绑定同一个条目。编辑时禁止切换列表。
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Item {
    id: lib
    property bool trash: false
    property var rows: []
    property var current: ({})
    property var draft: null
    property bool editing: draft !== null
    function select(id) {
        current = id ? vault.detail(false, id) : ({});
    }
    function reload(preferredId = current.id) {
        if (!search || !vault.opened)
            return;
        rows = vault.entries(false, trash, "", search.text);
        let same = rows.find(row => row.id === preferredId);
        select(same ? same.id : rows.length ? rows[0].id : "");
    }
    function newEntry() {
        vault.clearError();
        draft = {
            kind: "login",
            parent: "",
            title: "",
            url: "",
            notes: "",
            password: "",
            username: ""
        };
    }
    function editCurrent() {
        if (current.editable && !trash) {
            vault.clearError();
            draft = Object.assign({}, current);
        }
    }
    Component.onCompleted: reload()
    Connections {
        target: vault
        function onContentsChanged() {
            if (!lib.editing)
                lib.reload();
        }
    }
    RowLayout {
        anchors.fill: parent
        spacing: 0
        ColumnLayout {
            Layout.fillHeight: true
            Layout.preferredWidth: Math.min(295, lib.width * 0.36)
            Layout.margins: 16
            spacing: 10
            RowLayout {
                Layout.fillWidth: true
                Label {
                    text: qsTr("密码库")
                    font.pixelSize: 24
                    font.bold: true
                    Layout.fillWidth: true
                }
                GlyphButton {
                    objectName: "addEntry"
                    visible: !trash
                    enabled: !editing && !vault.busy
                    label: qsTr("新增密码")
                    glyph: "\uE710"
                    onClicked: lib.newEntry()
                }
            }
            FormField {
                id: search
                objectName: "loginSearch"
                Layout.fillWidth: true
                placeholderText: lib.trash ? qsTr("搜索回收站") : qsTr("搜索密码库")
                enabled: !editing
                onTextChanged: lib.reload()
            }
            Label {
                Layout.fillWidth: true
                elide: Text.ElideRight
                text: lib.trash ? qsTr("回收站") : qsTr("登录条目")
            }
            ListView {
                boundsBehavior: Flickable.StopAtBounds
                id: list
                Layout.fillWidth: true
                Layout.fillHeight: true
                clip: true
                spacing: 2
                model: lib.rows
                enabled: !lib.editing && !vault.busy
                delegate: Button {
                    id: rowButton
                    flat: true
                    topPadding: 7
                    bottomPadding: 7
                    leftPadding: 12
                    rightPadding: 10
                    background: Rectangle {
                        radius: 5
                        color: rowButton.highlighted ? Qt.alpha(rowButton.palette.accent, 0.12) : rowButton.hovered ? Qt.alpha(rowButton.palette.text, 0.05) : "transparent"
                        Rectangle {
                            visible: rowButton.highlighted
                            width: 3
                            height: 16
                            radius: 2
                            anchors.verticalCenter: parent.verticalCenter
                            color: rowButton.palette.accent
                        }
                    }
                    required property var modelData
                    width: ListView.view.width
                    highlighted: modelData.id === lib.current.id
                    contentItem: Column {
                        spacing: 2
                        Label {
                            width: parent.width
                            text: modelData.title
                            textFormat: Text.PlainText
                            elide: Text.ElideRight
                            font.weight: Font.DemiBold
                        }
                        Label {
                            width: parent.width
                            text: modelData.username || modelData.url
                            elide: Text.ElideRight
                            opacity: 0.72
                            font.pixelSize: 12
                        }
                    }
                    onClicked: lib.select(modelData.id)
                    onDoubleClicked: {
                        lib.select(modelData.id);
                        lib.editCurrent();
                    }
                }
                ScrollBar.vertical: ScrollBar {}
            }
            TrashNavigation {
                objectName: "passwordTrash"
                Layout.fillWidth: true
                enabled: !lib.editing && !vault.busy
                inTrash: lib.trash
                returnLabel: qsTr("返回密码库")
                onClicked: {
                    lib.trash = !lib.trash;
                    if (search.text)
                        search.clear();
                    else
                        lib.reload();
                }
            }
        }
        Rectangle {
            Layout.fillHeight: true
            implicitWidth: 1
            color: Qt.alpha(palette.text, 0.12)
        }
        ColumnLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.margins: 24
            spacing: 8
            BoundedScrollView {
                id: detailScroll
                Layout.fillWidth: true
                Layout.fillHeight: true
                contentWidth: availableWidth
                clip: true
                Loader {
                    width: detailScroll.availableWidth
                    sourceComponent: lib.editing || lib.current.id ? detailComponent : emptyComponent
                }
            }
            Label {
                Layout.fillWidth: true
                visible: !!vault.error
                text: vault.error
                color: "#b23d31"
                wrapMode: Text.Wrap
            }
        }
    }
    Component {
        id: emptyComponent
        Label {
            topPadding: 36
            horizontalAlignment: Text.AlignHCenter
            opacity: 0.72
            text: search.text ? qsTr("没有匹配的条目") : trash ? qsTr("回收站为空") : qsTr("还没有条目")
        }
    }
    Component {
        id: detailComponent
        LoginDetail {
            entry: lib.editing ? lib.draft : lib.current
            editing: lib.editing
            trash: lib.trash
            onEditRequested: lib.editCurrent()
            onRemoveRequested: {
                remove.entryId = lib.current.id;
                remove.entryTitle = lib.current.title;
                remove.open();
            }
            onFinished: savedId => {
                lib.draft = null;
                lib.reload(savedId || lib.current.id);
            }
        }
    }
    ConfirmDialog {
        id: remove
        objectName: "removeLoginDialog"
        // 弹窗打开时固定条目，后台刷新选中项后也只能删除用户看到的目标。
        property string entryId
        property string entryTitle
        parent: Overlay.overlay
        anchors.centerIn: parent
        title: qsTr("移到回收站？")
        modal: true
        confirmText: qsTr("移到回收站")
        confirmIcon: ActionButton.DeleteIcon
        Label {
            text: remove.entryTitle
            textFormat: Text.PlainText
            elide: Text.ElideRight
        }
        onAccepted: vault.itemAction(false, entryId, "remove")
    }
}
