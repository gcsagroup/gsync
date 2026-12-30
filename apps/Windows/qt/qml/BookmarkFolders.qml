// 展开状态只影响树中可见的文件夹，选择某个文件夹才会切换右侧内容。
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import "BookmarkTree.js" as Tree

ColumnLayout {
    id: tree
    required property var folders
    required property string selected
    required property bool trash
    signal choose(string folder)
    readonly property alias view: listing
    signal showTrash
    property var expanded: ({})
    readonly property var index: Tree.build(folders)
    readonly property var visibleRows: Tree.visible(index, expanded)
    function toggle(id) {
        expanded = Object.assign({}, expanded, {
            [id]: !expanded[id]
        });
    }
    function reveal(id) {
        const next = Tree.reveal(index, expanded, id);
        if (next !== expanded) expanded = next;
        const position = visibleRows.findIndex(entry => entry.node.id === id);
        if (position >= 0)
            listing.positionViewAtIndex(position, ListView.Contain);
    }
    ListView {
        boundsBehavior: Flickable.StopAtBounds
        id: listing
        objectName: "folderList"
        Accessible.name: qsTr("收藏夹目录")
        Layout.fillWidth: true
        Layout.fillHeight: true
        clip: true
        spacing: 2
        model: tree.visibleRows
        delegate: Item {
            id: branch
            required property var modelData
            readonly property alias dragHandle: choose
            readonly property var node: modelData.node
            readonly property bool active: !tree.trash && tree.selected === node.id
            width: ListView.view.width
            height: UiSize.Form
            Rectangle {
                anchors.fill: parent
                radius: 8
                color: branch.active ? Qt.alpha(palette.accent, 0.10) : choose.hovered || arrow.hovered ? Qt.alpha(palette.text, 0.05) : "transparent"
            }
            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: Math.min(branch.modelData.depth * 14, branch.width / 3)
                spacing: 0
                GlyphButton {
                    id: arrow
                    objectName: "folderToggle-" + branch.node.id
                    Layout.preferredWidth: 26
                    opacity: enabled ? 1 : 0
                    enabled: tree.index.children.has(branch.node.id)
                    glyphSize: UiGlyph.Indicator
                    glyph: tree.expanded[branch.node.id] ? "\uE70D" : "\uE76C"
                    label: tree.expanded[branch.node.id] ? qsTr("折叠文件夹") : qsTr("展开文件夹")
                    onClicked: tree.toggle(branch.node.id)
                }
                Button {
                    id: choose
                    objectName: "folderTree-" + branch.node.id
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    leftPadding: 2
                    rightPadding: 6
                    flat: true
                    background: null
                    Accessible.name: branch.node.title
                    contentItem: RowLayout {
                        spacing: 8
                        FolderIcon {
                            ink: branch.active ? palette.accent : palette.text
                        }
                        Label {
                            Layout.fillWidth: true
                            text: branch.node.title
                            textFormat: Text.PlainText
                            elide: Text.ElideRight
                            font.weight: branch.active ? Font.DemiBold : Font.Normal
                        }
                    }
                    onClicked: tree.choose(branch.node.id)
                    Keys.onRightPressed: {
                        if (tree.index.children.has(branch.node.id) && !tree.expanded[branch.node.id])
                            tree.toggle(branch.node.id);
                    }
                    Keys.onLeftPressed: {
                        if (tree.expanded[branch.node.id])
                            tree.toggle(branch.node.id);
                        else if (tree.index.parents.get(branch.node.id))
                            tree.choose(tree.index.parents.get(branch.node.id));
                    }
                }
            }
        }
        ScrollBar.vertical: ScrollBar {}
    }
    TrashNavigation {
        objectName: "bookmarkTrash"
        Layout.fillWidth: true
        inTrash: tree.trash
        returnLabel: qsTr("返回收藏夹")
        onClicked: tree.showTrash()
    }
}
