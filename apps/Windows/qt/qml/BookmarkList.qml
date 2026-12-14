// 一行对应一个条目。打开和管理操作各自绑定当前行的身份，搜索和分页共用同一套交互。
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

ListView {
    boundsBehavior: Flickable.StopAtBounds
    id: list
    required property bool hasMore
    required property string emptyText
    signal activate(var row)
    signal edit(var row)
    signal removeRow(var row)
    signal relocate(var row)
    signal copyUrl(var row)
    signal step(var row, bool upward)
    property string selectedId: ""
    required property bool trash
    signal restore(var row)
    signal loadMore
    clip: true
    spacing: 2
    delegate: Item {
        id: itemRow
        required property var modelData
        readonly property var node: modelData
        readonly property alias dragHandle: open
        readonly property bool showActions: !list.trash && !node.rootRole && (hover.hovered || editButton.hovered || removeButton.hovered || open.visualFocus || editButton.visualFocus || removeButton.visualFocus || editButton.pressed || removeButton.pressed)
        HoverHandler { id: hover }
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
                    if (event.key === Qt.Key_Delete)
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
                Layout.preferredWidth: 2 * UiSize.Compact
                Layout.preferredHeight: UiSize.Compact
                visible: !list.trash && !itemRow.node.rootRole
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
    Label {
        visible: !list.count
        anchors.centerIn: parent
        text: list.emptyText
        opacity: 0.72
    }
    ScrollBar.vertical: ScrollBar {}
}
