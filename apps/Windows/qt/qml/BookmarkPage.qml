// 收藏页以当前文件夹为浏览位置，搜索和回收站单独显示；编辑草稿保留条目的原始修订。
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Item {
    id: page
    property var folders: []
    property string folder: ""
    property bool trash: false
    property var rows: []
    property var cursor: ({})
    property var draft: null
    readonly property bool editing: draft !== null
    property var target: ({})
    property string feedback: ""
    readonly property string query: search.text.trim()
    function clearFeedback() {
        feedback = "";
        vault.clearError();
    }
    function readPage(after) {
        const result = vault.directory(folder, after);
        if (!result.rows) {
            rows = [];
            cursor = ({});
            return;
        }
        rows = result.append ? rows.concat(result.rows) : result.rows;
        cursor = result.next;
    }
    function reload(keepPosition = false) {
        if (!vault.opened)
            return;
        const offset = list.contentY - list.originY;
        const loaded = rows.length;
        cursor = ({});
        if (trash || query)
            rows = vault.entries(true, trash, folder, query);
        else {
            readPage({});
            // 修订变化会使分页游标失效，从新游标补回之前已浏览的页。
            while (keepPosition && rows.length < loaded && cursor.id) {
                const count = rows.length;
                readPage(cursor);
                if (rows.length <= count)
                    break;
            }
        }
        if (keepPosition) {
            list.forceLayout();
            list.contentY = list.originY + Math.max(0, Math.min(offset, list.contentHeight - list.height));
        } else
            list.positionViewAtBeginning();
    }
    function refresh(keepPosition = false) {
        folders = vault.folders();
        if (!folder || !folders.some(item => item.id === folder)) {
            const home = folders.find(item => item.rootRole === "toolbar") || folders.find(item => !item.parent);
            folder = home ? home.id : "";
            if (home)
                tree.expanded = Object.assign({}, tree.expanded, {
                    [home.id]: true
                });
        }
        reload(keepPosition);
    }
    function browse(id, recycle) {
        list.selectedId = "";
        clearFeedback();
        trash = recycle;
        folder = id;
        if (query)
            search.clear();
        else {
            search.clear();
            reload();
        }
        if (id && !recycle)
            tree.reveal(id);
    }
    function activate(row) {
        if (row.kind === "folder")
            browse(row.id, false);
        else if (!row.url && row.editable)
            edit(row, false);
        else if (row.url && !systemUi.openWeb(row.url))
            feedback = qsTr("无法打开此网址，可按 Ctrl+C 复制");
    }
    function createSubfolder(directory) {
        clearFeedback();
        editorDialog.begin({kind: "folder", parent: directory});
    }
    function edit(row, move) {
        clearFeedback();
        const value = vault.detail(true, row.id);
        if (!value.id)
            return;
        if (move)
            draft = value;
        else
            editorDialog.begin(value);
    }
    Shortcut {
        sequences: [StandardKey.Find]
        enabled: !page.editing && page.visible && !editorDialog.visible && !webTools.visible && !remove.visible
        onActivated: {
            search.forceActiveFocus();
            search.selectAll();
        }
    }
    onQueryChanged: if (list && vault.opened) {
        list.selectedId = "";
        reload();
    }
    Component.onCompleted: refresh()
    Connections {
        target: vault
        function onContentsChanged() {
            if (!page.editing)
                page.refresh(true);
        }
    }
    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 20
        spacing: 12
        RowLayout {
            Layout.fillWidth: true
            spacing: 8
            Label {
                text: qsTr("收藏夹")
                font.pixelSize: 24
                font.bold: true
            }
            Item {
                Layout.fillWidth: true
            }
            FormField {
                id: search
                objectName: "bookmarkSearch"
                Layout.preferredWidth: Math.min(290, page.width * 0.35)
                enabled: !page.editing
                placeholderText: page.trash ? qsTr("搜索回收站") : qsTr("搜索收藏夹")
            }
            ActionButton {
                objectName: "openWebTools"
                text: qsTr("网页工具")
                enabled: !page.editing && !vault.busy
                onClicked: webTools.begin()
            }
        }
        Rectangle {
            Layout.fillWidth: true
            implicitHeight: 1
            color: Qt.alpha(palette.text, 0.12)
        }
        RowLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: 16
            BookmarkFolders {
                id: tree
                Layout.preferredWidth: Math.min(205, page.width * 0.28)
                Layout.maximumWidth: Layout.preferredWidth
                Layout.fillHeight: true
                folders: page.folders
                selected: page.query ? "" : page.folder
                trash: page.trash
                enabled: !page.editing && !vault.busy
                onChoose: id => page.browse(id, false)
                onShowTrash: page.browse(page.folder, true)
            }
            Rectangle {
                Layout.fillHeight: true
                implicitWidth: 1
                color: Qt.alpha(palette.text, 0.12)
            }
            ColumnLayout {
                Layout.fillWidth: true
                Layout.fillHeight: true
                spacing: 9
                RowLayout {
                    id: directoryHeader
                    Layout.minimumHeight: 34
                    readonly property var node: tree.index.byId.get(page.folder)
                    readonly property bool showActions: !!node && !page.trash && !page.query
                    visible: !page.editing
                    Layout.fillWidth: true
                    Label {
                        objectName: "bookmarkLocation"
                        Layout.fillWidth: true
                        font.pixelSize: 19
                        font.weight: Font.DemiBold
                        textFormat: Text.PlainText
                        elide: Text.ElideRight
                        text: page.query ? qsTr("搜索结果") : page.trash ? qsTr("回收站") : tree.index.byId.get(page.folder)?.title || qsTr("收藏夹")
                    }
                    // 两个入口只作用于当前目录；搜索结果和回收站没有创建目标。
                    Row {
                        visible: directoryHeader.showActions
                        enabled: !vault.busy
                        spacing: 3
                        AddTool {
                            objectName: "newFolderHere"
                            text: qsTr("添加文件夹")
                            icon.source: "qrc:/icons/folder-add.svg"
                            onClicked: page.createSubfolder(page.folder)
                        }
                        AddTool {
                            objectName: "bookmarkNew"
                            text: qsTr("添加书签")
                            icon.source: "qrc:/icons/bookmark-add.svg"
                            onClicked: {
                                page.clearFeedback();
                                editorDialog.begin({kind: "bookmark", parent: page.folder});
                            }
                        }
                    }
                }
                BookmarkList {
                    id: list
                    objectName: "bookmarkList"
                    Layout.fillHeight: true
                    Layout.fillWidth: true
                    visible: !page.editing
                    enabled: !vault.busy
                    model: page.rows
                    hasMore: !!page.cursor.id
                    trash: page.trash
                    onRestore: row => vault.itemAction(true, row.id, "recover")
                    emptyText: page.query ? qsTr("没有匹配的收藏") : page.trash ? qsTr("回收站为空") : qsTr("文件夹为空")
                    onActivate: row => page.activate(row)
                    onEdit: row => page.edit(row, false)
                    onRelocate: row => page.edit(row, true)
                    onRemoveRow: row => {
                        page.clearFeedback();
                        page.target = row;
                        remove.open();
                    }
                    onCopyUrl: row => { if (!systemUi.copy(row.url)) page.feedback = qsTr("复制失败，请重试"); }
                    onStep: (row, upward) => vault.itemAction(true, row.id, upward ? "up" : "down")
                    onLoadMore: page.readPage(page.cursor)
                }
                ScrollView {
                    id: editorScroll
                    Layout.fillHeight: true
                    Layout.fillWidth: true
                    visible: page.editing
                    clip: true
                    contentWidth: availableWidth
                    Loader {
                        width: editorScroll.availableWidth
                        active: page.editing
                        sourceComponent: BookmarkMoveEditor {
                            draft: page.draft
                            Component.onCompleted: Qt.callLater(chooseDestination)
                            onFinished: {
                                page.draft = null;
                                page.refresh();
                            }
                        }
                    }
                }
                Label {
                    visible: !!text && !editorDialog.visible && !webTools.visible
                    Layout.fillWidth: true
                    wrapMode: Text.Wrap
                    text: page.feedback || vault.error
                    color: "#b23d31"
                }
            }
        }
    }
    component AddTool: ToolButton {
        implicitWidth: 36
        implicitHeight: 36
        horizontalPadding: 6
        verticalPadding: 6
        icon.width: 22
        icon.height: 22
        icon.color: palette.accent
        display: AbstractButton.IconOnly
        Accessible.name: text
    }
    BookmarkEditorDialog {
        id: editorDialog
        onCreated: directory => page.browse(directory, false)
    }
    BookmarkDragLayer {
        anchors.fill: parent
        listView: list
        treeView: tree.view
        directory: page.folder
        folderIndex: tree.index.byId
        searching: !!page.query
        enabled: !page.editing && !page.trash && !vault.busy
        onActivate: (row, inTree) => inTree ? page.browse(row.id, false) : page.activate(row)
        onDropped: (row, folderId, anchorId, after) => vault.placeBookmark(row.id, row.parent, folderId, anchorId, after)
    }
    BookmarkTools {
        id: webTools
        parent: Overlay.overlay
        currentFolder: page.trash ? "" : page.folder
        selectedBookmark: list.selectedId
        folders: page.folders
        onLocateBookmark: id => {
            const entry = vault.detail(true, id)
            if (!entry.id) return
            page.browse(entry.parent, false)
            while (page.cursor.id && !page.rows.some(r => r.id === id)) {
                const before = page.rows.length
                page.readPage(page.cursor)
                if (page.rows.length <= before) break
            }
            list.selectedId = id
            const index = page.rows.findIndex(r => r.id === id)
            if (index >= 0) list.positionViewAtIndex(index, ListView.Contain)
        }
    }
    ConfirmDialog {
        id: remove
        objectName: "bookmarkRemoveDialog"
        implicitWidth: 380
        width: Math.min(implicitWidth,page.width-32)
        parent: Overlay.overlay
        anchors.centerIn: parent
        modal: true
        title: qsTr("移到回收站？")
        confirmName: "confirmBookmarkRemoval"
        confirmText: qsTr("移到回收站")
        confirmIcon: ActionButton.DeleteIcon
        Label {
            text: page.target.title || ""
            textFormat: Text.PlainText
        }
        onAccepted: vault.itemAction(true, page.target.id, "remove")
    }
}
