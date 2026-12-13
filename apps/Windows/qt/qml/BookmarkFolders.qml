// 展开状态只影响树中可见的文件夹，选择某个文件夹才会切换右侧内容。
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

ColumnLayout {
    id: tree
    required property var folders
    required property string selected
    required property bool trash
    signal choose(string folder)
    readonly property alias view: listing
    signal showTrash
    property var expanded: ({})
    readonly property var index: {
        const byId = new Map(), children = new Map();
        for (const folder of folders) {
            byId.set(folder.id, folder);
            if (!children.has(folder.parent))
                children.set(folder.parent, []);
            children.get(folder.parent).push(folder);
        }
        return {
            byId,
            children
        };
    }
    readonly property var visibleRows: {
        // 迭代展开可见分支，避免深目录递归；损坏的环不能造成无限遍历。
        const seen = new Set(), result = [];
        const stack = (index.children.get("") || []).map(node => ({
                    node,
                    depth: 0
                })).reverse();
        while (stack.length) {
            const row = stack.pop(), id = row.node.id;
            if (seen.has(id))
                continue;
            seen.add(id);
            result.push(row);
            const children = index.children.get(id);
            if (expanded[id] && children)
                for (let i = children.length - 1; i >= 0; --i)
                    stack.push({
                        node: children[i],
                        depth: row.depth + 1
                    });
        }
        return result;
    }
    function toggle(id) {
        expanded = Object.assign({}, expanded, {
            [id]: !expanded[id]
        });
    }
    function reveal(id) {
        let row = index.byId.get(id);
        const next = Object.assign({}, expanded), seen = new Set();
        while (row && row.parent && !seen.has(row.parent)) {
            seen.add(row.parent);
            next[row.parent] = true;
            row = index.byId.get(row.parent);
        }
        expanded = next;
        const position = visibleRows.findIndex(entry => entry.node.id === id);
        if (position >= 0)
            listing.positionViewAtIndex(position, ListView.Contain);
    }
    Label {
        Layout.leftMargin: 8
        text: qsTr("文件夹")
        font.weight: Font.DemiBold
        opacity: 0.75
    }
    ListView {
        id: listing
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
            height: 38
            Rectangle {
                anchors.fill: parent
                radius: 5
                color: branch.active ? Qt.alpha(palette.accent, 0.13) : choose.hovered || arrow.hovered ? Qt.alpha(palette.text, 0.05) : "transparent"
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
                        else if (branch.node.parent)
                            tree.choose(branch.node.parent);
                    }
                }
            }
        }
        ScrollBar.vertical: ScrollBar {}
    }
    Button {
        objectName: "bookmarkTrash"
        Layout.fillWidth: true
        flat: true
        text: qsTr("回收站")
        contentItem: RowLayout {
            spacing: 10
            Label {
                Layout.leftMargin: 6
                text: "\uE74D"
                font.family: "Segoe MDL2 Assets"
            }
            Label {
                Layout.fillWidth: true
                text: qsTr("回收站")
            }
        }
        highlighted: tree.trash
        onClicked: tree.showTrash()
    }
}
