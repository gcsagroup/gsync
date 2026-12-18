// 一行对应一个条目。打开和管理操作各自绑定当前行的身份，搜索和分页共用同一套交互。
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

ListView {
    boundsBehavior: Flickable.StopAtBounds
    id: list
    required property bool hasMore
    signal activate(var row)
    signal edit(var row)
    signal removeRow(var row)
    signal relocate(var row)
    signal copyUrl(var row)
    signal webTool(var row, string operation)
    signal step(var row, bool upward)
    property string selectedId: ""
    required property bool trash
    signal restore(var row)
    signal loadMore
    clip: true
    spacing: 2
    // 全列表共用一个菜单。固定打开时的收藏，分页及搜索刷新后不沿用旧行。
    function showTools(row, anchor, x, y) {
        if (!enabled || trash || row.kind !== "bookmark" || !row.url) return
        selectedId = row.id
        tools.target = row
        tools.popup(anchor.mapToItem(tools.parent, x, y))
    }
    onModelChanged: if (tools.visible) tools.close()
    Menu {
        id: tools
        objectName: "bookmarkToolsMenu"
        property var target: null
        parent: Overlay.overlay
        popupType: Popup.Item
        margins: 8
        width: 184
        component WebAction: MenuItem {
            required property string operation
            objectName: "bookmarkTool-" + operation
            onTriggered: {
                const row = tools.target
                if (row && list.enabled && !list.trash && list.model.some(r => r.id === row.id && r.url === row.url))
                    list.webTool(row, operation)
            }
        }
        WebAction { text: qsTr("检测网址"); operation: "check" }
        MenuSeparator {}
        WebAction { text: qsTr("导出 HTML"); operation: "html" }
        WebAction { text: qsTr("导出 Markdown"); operation: "md" }
        WebAction { text: qsTr("导出 PDF"); operation: "pdf" }
    }
    delegate: Item {
        id: itemRow
        required property var modelData
        readonly property var node: modelData
        readonly property alias dragHandle: open
        readonly property bool canUseTools: !list.trash && node.kind === "bookmark" && !!node.url
        readonly property bool showActions: !list.trash && !node.rootRole
            && (hover.hovered || open.visualFocus || more.hovered || more.visualFocus || more.pressed
                || editButton.hovered || editButton.visualFocus || editButton.pressed
                || removeButton.hovered || removeButton.visualFocus || removeButton.pressed
                || (tools.visible && tools.target?.id === node.id))
        HoverHandler { id: hover }
        TapHandler {
            enabled: itemRow.canUseTools
            acceptedButtons: Qt.RightButton
            onTapped: point => list.showTools(itemRow.node, itemRow, point.position.x, point.position.y)
        }
        width: ListView.view.width
        height: 52
        Rectangle {
            anchors.fill: parent
            radius: 6
            color: !list.trash && itemRow.node.id === list.selectedId ? Qt.alpha(palette.accent, 0.13)
                 : hover.hovered || open.visualFocus ? Qt.alpha(palette.accent, 0.07) : "transparent"
        }
        RowLayout {
            anchors.fill: parent
            spacing: 4
            Button {
                id: open
                objectName: "bookmarkRow-" + itemRow.modelData.id
                enabled: !list.trash
                Layout.fillWidth: true
                Layout.fillHeight: true
                leftPadding: 12
                flat: true
                background: null
                Accessible.name: itemRow.modelData.title
                contentItem: RowLayout {
                    spacing: 12
                    FolderIcon {
                        visible: itemRow.modelData.kind === "folder"
                        ink: !list.trash && list.selectedId === itemRow.node.id ? palette.accent : palette.buttonText
                    }
                    BookmarkIcon {
                        visible: itemRow.node.kind === "bookmark"
                        address: itemRow.node.url
                        fetchIcon: !list.trash
                    }
                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 1
                        Label {
                            text: itemRow.modelData.title
                            textFormat: Text.PlainText
                            Layout.fillWidth: true
                            elide: Text.ElideRight
                            font.weight: Font.DemiBold
                        }
                        Label {
                            text: itemRow.modelData.url
                            visible: !!text
                            textFormat: Text.PlainText
                            Layout.fillWidth: true
                            elide: Text.ElideMiddle
                            opacity: 0.72
                            font.pixelSize: 12
                        }
                    }
                }
                onClicked: list.selectedId = itemRow.node.id
                onDoubleClicked: list.activate(itemRow.node)
                Accessible.onPressAction: list.activate(itemRow.node)
                Keys.onPressed: event => {
                    if (list.trash)
                        return;
                    if (event.key === Qt.Key_Return || event.key === Qt.Key_Enter) {
                        list.activate(itemRow.node);
                        event.accepted = true;
                        return;
                    }
                    if (itemRow.node.rootRole)
                        return;
                    if (itemRow.canUseTools && (event.key === Qt.Key_Menu ||
                            (event.key === Qt.Key_F10 && event.modifiers === Qt.ShiftModifier)))
                        more.openMenu();
                    else if (event.key === Qt.Key_Delete)
                        list.removeRow(itemRow.node);
                    else if (event.key === Qt.Key_F2)
                        list.edit(itemRow.node);
                    else if (event.matches(StandardKey.Copy) && itemRow.node.url)
                        list.copyUrl(itemRow.node);
                    else if (event.modifiers === Qt.ControlModifier && event.key === Qt.Key_M)
                        list.relocate(itemRow.node);
                    else if (event.modifiers === Qt.AltModifier && (event.key === Qt.Key_Up || event.key === Qt.Key_Down))
                        list.step(itemRow.node, event.key === Qt.Key_Up);
                    else
                        return;
                    event.accepted = true;
                }
            }
            // 固定操作区宽度，悬停只改变可见性，标题和拖动命中区域保持原位。
            Row {
                Layout.rightMargin: 6
                Layout.preferredWidth: (itemRow.canUseTools ? 3 : 2) * UiSize.Compact
                Layout.preferredHeight: UiSize.Compact
                visible: !list.trash && !itemRow.node.rootRole
                GlyphButton {
                    id: more
                    objectName: "bookmarkMore-" + itemRow.node.id
                    visible: itemRow.canUseTools
                    opacity: itemRow.showActions ? 1 : 0
                    glyph: "\uE712"
                    label: qsTr("网页工具") + " · " + itemRow.node.title
                    function openMenu() { list.showTools(itemRow.node, more, width - tools.width, height) }
                    onClicked: openMenu()
                }
                GlyphButton {
                    id: editButton
                    objectName: "editBookmark-" + itemRow.node.id
                    visible: itemRow.node.editable
                    opacity: itemRow.showActions ? 1 : 0
                    glyph: "\uE70F"
                    label: qsTr("编辑") + " · " + itemRow.node.title
                    onClicked: list.edit(itemRow.node)
                }
                GlyphButton {
                    id: removeButton
                    objectName: "removeBookmark-" + itemRow.node.id
                    opacity: itemRow.showActions ? 1 : 0
                    glyph: "\uE74D"
                    label: qsTr("移到回收站") + " · " + itemRow.node.title
                    onClicked: list.removeRow(itemRow.node)
                }
            }
            ActionButton {
                actionIcon: ActionButton.RestoreIcon
                compact: true
                objectName: "restoreBookmark-" + itemRow.modelData.id
                visible: list.trash
                text: qsTr("恢复")
                Layout.rightMargin: 6
                onClicked: list.restore(itemRow.modelData)
            }
        }
    }
    footer: Button {
        visible: list.hasMore
        height: visible ? implicitHeight : 0
        text: qsTr("加载更多")
        onClicked: list.loadMore()
    }
    ScrollBar.vertical: ScrollBar {}
}
