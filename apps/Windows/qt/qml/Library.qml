// 列表与详情共用选中身份；修改和回收操作始终绑定同一个条目。编辑时禁止切换列表。
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Item {
    id: lib
    required property bool bookmarks
    property bool trash: false
    property var path: []
    property string folder: path.length ? path[path.length - 1].id : ""
    property var rows: []
    property var cursor: ({})
    property var current: ({})
    property var draft: null
    property bool editing: draft !== null
    property bool revealed: false
    function select(id) {
        revealed = false;
        current = id ? vault.detail(bookmarks, id) : ({});
    }
    function readPage(after) {
        let page = vault.directory(folder, after);
        if (!page.rows)
            return;
        rows = page.append ? rows.concat(page.rows) : page.rows;
        cursor = page.next;
    }
    function reload() {
        if (!search || !vault.opened)
            return;
        cursor = ({});
        if (bookmarks && !trash && !search.text)
            readPage({});
        else
            rows = vault.entries(bookmarks, trash, folder, search.text);
        let same = rows.find(row => row.id === current.id);
        select(same ? same.id : rows.length ? rows[0].id : "");
    }
    function newEntry(kind) {
        vault.clearError();
        draft = {
            kind: kind,
            parent: folder,
            title: "",
            url: "",
            notes: "",
            password: "",
            username: ""
        };
    }
    function enterFolder() {
        path = path.concat([
            {
                id: current.id,
                title: current.title
            }
        ]);
        search.clear();
        reload();
    }
    function editCurrent() {
        if (current.editable && !trash) {
            vault.clearError();
            draft = Object.assign({}, current);
        }
    }
    onBookmarksChanged: {
        path = [];
        trash = false;
        current = ({});
        if (search)
            search.clear();
        reload();
    }
    Component.onCompleted: reload()
    BookmarkTools {
        id: webTools
        parent: Overlay.overlay
    }
    Connections {
        target: vault
        function onContentsChanged() {
            if (!lib.editing)
                lib.reload();
        }
    }
    Connections {
        target: lib.Window.window
        function onActiveChanged() {
            if (!lib.Window.window.active)
                lib.revealed = false;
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
                    text: bookmarks ? qsTr("收藏夹") : qsTr("密码库")
                    font.pixelSize: 24
                    font.bold: true
                    Layout.fillWidth: true
                }
                GlyphButton {
                    objectName: "addEntry"
                    visible: !trash
                    enabled: !editing && !vault.busy
                    label: bookmarks ? qsTr("新增收藏") : qsTr("新增密码")
                    glyph: "\uE710"
                    onClicked: lib.newEntry(bookmarks ? "bookmark" : "login")
                }
            }
            TextField {
                id: search
                Layout.fillWidth: true
                placeholderText: bookmarks ? qsTr("搜索收藏夹") : qsTr("搜索密码库")
                enabled: !editing
                onTextChanged: lib.reload()
            }
            RowLayout {
                Layout.fillWidth: true
                Button {
                    visible: bookmarks && !!folder && !trash
                    flat: true
                    text: "‹"
                    Accessible.name: qsTr("上级目录")
                    enabled: !editing
                    onClicked: {
                        lib.path = lib.path.slice(0, -1);
                        lib.reload();
                    }
                }
                Label {
                    Layout.fillWidth: true
                    elide: Text.ElideRight
                    text: trash ? qsTr("回收站") : bookmarks ? (path.length ? path[path.length - 1].title : qsTr("全部收藏")) : qsTr("登录条目")
                }
                GlyphButton {
                    visible: bookmarks && !trash
                    enabled: !editing && !vault.busy
                    label: qsTr("网页工具")
                    glyph: "\uE774"
                    onClicked: webTools.begin()
                }
                GlyphButton {
                    visible: bookmarks && !trash
                    enabled: !editing
                    label: qsTr("新建目录")
                    glyph: "\uE8F4"
                    onClicked: lib.newEntry("folder")
                }
                GlyphButton {
                    enabled: !editing
                    label: trash ? qsTr("返回条目") : qsTr("回收站")
                    glyph: trash ? "\uE72B" : "\uE74D"
                    onClicked: {
                        lib.trash = !trash;
                        lib.reload();
                    }
                }
            }
            ListView {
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
                            text: modelData.kind === "folder" ? qsTr("目录") : modelData.username || modelData.url
                            elide: Text.ElideRight
                            opacity: 0.72
                            font.pixelSize: 12
                        }
                    }
                    onClicked: lib.select(modelData.id)
                    onDoubleClicked: {
                        lib.select(modelData.id);
                        if (!trash && modelData.kind === "folder")
                            lib.enterFolder();
                        else
                            lib.editCurrent();
                    }
                }
                footer: Button {
                    visible: !!lib.cursor.id
                    height: visible ? implicitHeight : 0
                    text: qsTr("加载更多")
                    onClicked: lib.readPage(lib.cursor)
                }
                ScrollBar.vertical: ScrollBar {}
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
            ScrollView {
                id: detailScroll
                Layout.fillWidth: true
                Layout.fillHeight: true
                contentWidth: availableWidth
                clip: true
                Loader {
                    width: detailScroll.availableWidth
                    sourceComponent: lib.editing ? editorComponent : !lib.current.id ? emptyComponent : detailComponent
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
        id: editorComponent
        EntryEditor {
            draft: lib.draft
            onFinished: {
                lib.draft = null;
                lib.reload();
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
        ColumnLayout {
            spacing: 14
            RowLayout {
                Layout.fillWidth: true
                Label {
                    Layout.fillWidth: true
                    text: lib.current.title || ""
                    textFormat: Text.PlainText
                    font.pixelSize: 23
                    font.bold: true
                    wrapMode: Text.Wrap
                }
                GlyphButton {
                    visible: !trash && !!lib.current.editable
                    glyph: "\uE70F"
                    label: qsTr("编辑")
                    onClicked: lib.editCurrent()
                }
                GlyphButton {
                    visible: !trash
                    glyph: "\uE712"
                    label: qsTr("更多操作")
                    onClicked: menu.open()
                    Menu {
                        id: menu
                        MenuItem {
                            text: qsTr("附件")
                            onTriggered: {
                                parts.refresh();
                                parts.open();
                            }
                        }
                        MenuItem {
                            visible: bookmarks
                            text: qsTr("上移")
                            onTriggered: vault.itemAction(bookmarks, current.id, "up")
                        }
                        MenuItem {
                            visible: bookmarks
                            text: qsTr("下移")
                            onTriggered: vault.itemAction(bookmarks, current.id, "down")
                        }
                        MenuSeparator {}
                        MenuItem {
                            text: qsTr("移到回收站")
                            onTriggered: remove.open()
                        }
                    }
                }
                Button {
                    visible: trash
                    text: qsTr("恢复")
                    onClicked: vault.itemAction(bookmarks, current.id, "recover")
                }
            }
            Button {
                visible: !trash && lib.current.kind === "folder"
                text: qsTr("打开目录")
                onClicked: lib.enterFolder()
            }
            Repeater {
                model: [
                    {
                        key: "url",
                        label: qsTr("网址")
                    },
                    {
                        key: "username",
                        label: qsTr("用户名")
                    },
                    {
                        key: "password",
                        label: qsTr("密码")
                    },
                    {
                        key: "notes",
                        label: qsTr("备注")
                    }
                ]
                ColumnLayout {
                    required property var modelData
                    visible: !!lib.current[modelData.key]
                    Layout.fillWidth: true
                    Rectangle {
                        Layout.fillWidth: true
                        implicitHeight: 1
                        color: Qt.alpha(palette.text, 0.12)
                    }
                    RowLayout {
                        Layout.fillWidth: true
                        Label {
                            Layout.preferredWidth: 52
                            text: modelData.label
                            opacity: 0.72
                        }
                        Label {
                            Layout.fillWidth: true
                            textFormat: Text.PlainText
                            text: modelData.key === "password" && !lib.revealed ? "••••••••" : lib.current[modelData.key] || ""
                            wrapMode: Text.WrapAnywhere
                        }
                        GlyphButton {
                            visible: modelData.key === "url"
                            glyph: "\uE8A7"
                            label: qsTr("打开网页")
                            onClicked: systemUi.openWeb(lib.current.url)
                        }
                        GlyphButton {
                            visible: modelData.key === "password"
                            glyph: lib.revealed ? "\uED1A" : "\uE7B3"
                            label: lib.revealed ? qsTr("隐藏密码") : qsTr("显示密码")
                            onClicked: lib.revealed = !lib.revealed
                        }
                        GlyphButton {
                            glyph: "\uE8C8"
                            label: qsTr("复制") + modelData.label
                            onClicked: systemUi.copy(lib.current[modelData.key])
                        }
                    }
                }
            }
        }
    }
    FluentDialog {
        id: remove
        parent: Overlay.overlay
        anchors.centerIn: parent
        title: qsTr("移到回收站？")
        modal: true
        standardButtons: Dialog.Ok | Dialog.Cancel
        onAccepted: vault.itemAction(bookmarks, current.id, "remove")
    }
    FluentDialog {
        id: parts
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: 420
        title: qsTr("条目附件")
        modal: true
        standardButtons: Dialog.Close
        property var files: []
        function refresh() {
            files = vault.attachments(bookmarks, current.id);
        }
        Connections {
            target: vault
            function onContentsChanged() {
                if (parts.opened)
                    parts.refresh();
            }
        }
        contentItem: ColumnLayout {
            ComboBox {
                id: part
                Layout.fillWidth: true
                model: parts.files
                textRole: "name"
            }
            RowLayout {
                Layout.fillWidth: true
                Button {
                    text: qsTr("添加")
                    onClicked: {
                        let f = systemUi.chooseFile(false, text, "*");
                        if (f)
                            vault.attachment(bookmarks, current.id, "", f, true);
                    }
                }
                Button {
                    text: qsTr("替换")
                    enabled: part.currentIndex >= 0
                    onClicked: {
                        let f = systemUi.chooseFile(false, text, "*");
                        if (f)
                            vault.attachment(bookmarks, current.id, parts.files[part.currentIndex].id, f, true);
                    }
                }
                Button {
                    text: qsTr("导出")
                    enabled: part.currentIndex >= 0
                    onClicked: {
                        let p = parts.files[part.currentIndex];
                        let f = systemUi.chooseFile(true, text, "*", p.name);
                        if (f)
                            vault.attachment(bookmarks, current.id, p.id, f, false);
                    }
                }
            }
        }
    }
}
