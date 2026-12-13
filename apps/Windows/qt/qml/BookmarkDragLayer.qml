// 拖动由页面持有，列表滚动或重建行后仍用稳定条目标识提交；列表单击选中，系统双击才打开。
import QtQuick
import QtQuick.Controls

MouseArea {
    id: layer
    required property ListView listView
    required property ListView treeView
    required property string directory
    required property var folderIndex
    required property bool searching
    signal activate(var row, bool inTree)
    signal dropped(var row, string folderId, string anchorId, bool after)
    property var sourceRow: null
    property bool fromTree: false
    property string previousClick: ""
    property bool openOnRelease: false
    property point start
    property point pointer
    property bool moving: false
    property var landing: null
    // 透明层仅在可拖的行主体命中。行末按钮、搜索框和滚动条直接接收原生鼠标事件。
    containmentMask: QtObject {
        function contains(point: point): bool {
            if (layer.sourceRow)
                return true;
            const slot = layer.sourceAt(point);
            return !!slot && slot.row.node.editable && !slot.row.node.rootRole;
        }
    }
    acceptedButtons: Qt.LeftButton
    preventStealing: true
    cursorShape: moving ? landing ? Qt.DragMoveCursor : Qt.ForbiddenCursor : Qt.ArrowCursor

    function hit(view, pt) {
        const local = view.mapFromItem(layer, pt.x, pt.y);
        if (!view.contains(local) || local.x >= view.width - 8)
            return null;
        const content = view.contentItem.mapFromItem(layer, pt.x, pt.y);
        return { view, row: view.itemAt(content.x, content.y), local };
    }
    function sourceAt(pt) {
        const hitRow = hit(treeView, pt) || hit(listView, pt);
        const handle = hitRow?.row?.dragHandle;
        if (!handle || !handle.enabled || !handle.contains(handle.mapFromItem(layer, pt.x, pt.y)))
            return null;
        return hitRow;
    }
    function destination(pt) {
        const slot = hit(treeView, pt) || hit(listView, pt);
        if (!slot)
            return null;
        const row = slot.row, node = row?.node;
        let folder, anchor = "", after = false, inside = true;
        if (!node) {
            // 列表底部空白可追加；分页页脚、行间隔和搜索空白不是目录。
            if (slot.view !== listView || searching || listView.hasMore ||
                    slot.local.y + listView.contentY < listView.originY + listView.contentHeight)
                return null;
            folder = directory;
        } else {
            if (node.id === sourceRow.id)
                return null;
            const y = row.mapFromItem(layer, pt.x, pt.y).y / row.height;
            inside = node.kind === "folder" && (node.rootRole || (y >= 0.24 && y <= 0.76) || searching);
            if (inside) {
                folder = node.id;
            } else {
                if (searching || !node.parent)
                    return null;
                folder = node.parent;
                anchor = node.id;
                after = y >= 0.5;
            }
        }
        const seen = new Set([sourceRow.id]);
        for (let id = folder; id; id = folderIndex.get(id)?.parent) {
            if (seen.has(id))
                return null;
            seen.add(id);
        }
        const viewTop = slot.view.mapToItem(layer, 0, 0);
        const top = row ? row.mapToItem(layer, 0, 0).y : viewTop.y;
        const bottom = row ? top + row.height : top + slot.view.height;
        const y1 = Math.max(viewTop.y, top);
        const y2 = Math.min(viewTop.y + slot.view.height, bottom);
        return {folder, anchor, after, inside, x: viewTop.x + 3,
                y: inside ? y1 : after ? y2 - 2 : y1, w: slot.view.width - 8, h: inside ? y2 - y1 : 2};
    }
    function clearGesture() {
        moving = false;
        sourceRow = null;
        landing = null;
        openOnRelease = false;
    }
    // 由 Windows/Qt 判定双击间隔与距离，再核对行身份；第二次按下后拖动仍只执行移动。
    onDoubleClicked: mouse => {
        const hitRow = sourceAt(Qt.point(mouse.x, mouse.y));
        openOnRelease = hitRow?.view === listView && hitRow.row.node.id === previousClick;
        mouse.accepted = false;
    }
    onPressed: mouse => {
        start = Qt.point(mouse.x, mouse.y);
        const hitRow = sourceAt(start);
        if (!hitRow || !hitRow.row.node.editable || hitRow.row.node.rootRole) {
            mouse.accepted = false;
            return;
        }
        hitRow.row.dragHandle.forceActiveFocus(Qt.MouseFocusReason);
        sourceRow = hitRow.row.node;
        fromTree = hitRow.view === treeView;
    }
    onPositionChanged: mouse => {
        if (!sourceRow)
            return;
        pointer = Qt.point(mouse.x, mouse.y);
        if (!moving && Math.hypot(pointer.x - start.x, pointer.y - start.y) >= Qt.styleHints.startDragDistance)
            moving = true;
        if (moving)
            landing = destination(pointer);
    }
    onReleased: mouse => {
        if (!sourceRow)
            return;
        const pt = Qt.point(mouse.x, mouse.y), row = sourceRow;
        const drop = moving ? destination(pt) : null;
        const activateRow = !moving && sourceAt(pt)?.row?.node.id === row.id;
        const open = activateRow && (fromTree || openOnRelease);
        previousClick = activateRow && !fromTree && !open ? row.id : "";
        if (activateRow && !fromTree)
            listView.selectedId = row.id;
        clearGesture();
        if (drop)
            dropped(row, drop.folder, drop.anchor, drop.after);
        else if (open)
            activate(row, fromTree);
    }
    onCanceled: clearGesture()
    onEnabledChanged: if (!enabled) clearGesture()
    Shortcut {
        sequence: "Escape"
        enabled: layer.moving
        onActivated: layer.clearGesture()
    }
    Timer {
        interval: 40
        repeat: true
        running: layer.moving
        onTriggered: {
            const slot = layer.hit(layer.treeView, layer.pointer) || layer.hit(layer.listView, layer.pointer);
            if (!slot)
                return;
            const view = slot.view, y = slot.local.y;
            const delta = y < 24 ? -10 : y > view.height - 24 ? 10 : 0;
            if (delta) {
                view.contentY = Math.max(view.originY, Math.min(view.originY + view.contentHeight - view.height, view.contentY + delta));
                layer.landing = layer.destination(layer.pointer);
            }
        }
    }
    Rectangle {
        visible: layer.moving && !!layer.landing
        x: layer.landing?.x ?? 0
        y: layer.landing?.y ?? 0
        width: layer.landing?.w ?? 0
        height: layer.landing?.h ?? 0
        radius: 5
        color: layer.landing?.inside ? Qt.alpha(palette.accent, 0.12) : palette.accent
        border.color: palette.accent
    }
    Rectangle {
        visible: layer.moving
        x: Math.max(0, Math.min(layer.width - width, layer.pointer.x + 12))
        y: Math.max(0, Math.min(layer.height - height, layer.pointer.y + 16))
        width: Math.min(200, title.implicitWidth + 22)
        height: 30
        radius: 6
        color: palette.base
        border.color: Qt.alpha(palette.text, 0.18)
        Label {
            id: title
            anchors.fill: parent
            anchors.margins: 4
            horizontalAlignment: Text.AlignHCenter
            verticalAlignment: Text.AlignVCenter
            elide: Text.ElideRight
            textFormat: Text.PlainText
            text: layer.sourceRow?.title || ""
        }
    }
}
