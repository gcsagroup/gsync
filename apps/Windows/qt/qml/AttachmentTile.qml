// 附件卡显示内存缩略图或系统类型图标。卡片复用时先丢弃旧图，锁库后不保留 Qt 图片缓存。
import QtQuick
import QtQuick.Controls

Control {
    id: tile
    required property var file
    required property string owner
    required property string revision
    required property int position
    required property bool readOnly
    readonly property bool hasExport: !!file.id && !file.source
    // 卡片和按钮共用一个显隐条件，键盘移入按钮时也保留整组操作。
    readonly property bool showActions: pointer.hovered || visualFocus || download.visualFocus || remove.visualFocus
    property double request: 0
    property string artwork: ""
    property bool thumbnail: false
    function reload() {
        artwork = ""
        thumbnail = false
        request = vault.opened && file ? vault.requestAttachmentPreview(owner, revision, file.id || "", file.name, file.source || "") : 0
    }
    // 同一帧设置 owner 和 file 只需一次请求，销毁卡片也会撤销尚未执行的定时器。
    Timer { id: previewTimer; interval: 0; running: true; onTriggered: tile.reload() }
    onFileChanged: if (previewTimer) previewTimer.restart()
    onOwnerChanged: if (previewTimer) previewTimer.restart()
    // 同一附件 ID 可被替换。修订变化时先撤销旧回调，再合并本帧的刷新。
    onRevisionChanged: {
        request = 0
        artwork = ""
        if (previewTimer) previewTimer.restart()
    }
    Connections {
        target: vault
        function onAttachmentPreviewReady(id, image, isThumbnail) {
            if (id !== tile.request) return
            tile.thumbnail = isThumbnail
            tile.artwork = image
        }
        function onLocked() { tile.request = 0; tile.artwork = "" }
    }
    signal exportRequested()
    signal removeRequested()

    objectName: "attachmentTile-" + position
    Accessible.name: file.name
    Accessible.role: Accessible.Grouping
    focusPolicy: Qt.TabFocus
    leftPadding: 0; rightPadding: 0; topPadding: 0; bottomPadding: 0
    topInset: 0; bottomInset: 0; leftInset: 0; rightInset: 0
    Keys.onDeletePressed: if (!readOnly) removeRequested()
    HoverHandler { id: pointer }

    background: Rectangle {
        radius: 10
        color: Qt.tint(palette.base, tile.showActions ? Qt.alpha(palette.accent, 0.08) : Qt.alpha(palette.text, 0.028))
    }
    contentItem: Item {
        // 图片与文件图标共享预览区域，每张卡片的文件名固定在同一基线上。
        Item {
            anchors { left: parent.left; right: parent.right; top: parent.top; bottom: footer.top }
            anchors.margins: 7
            Image {
                objectName: "attachmentArt-" + tile.position
                anchors.centerIn: parent
                width: tile.thumbnail ? parent.width : 36
                height: tile.thumbnail ? parent.height : 36
                source: tile.artwork
                fillMode: Image.PreserveAspectFit
                cache: false
                smooth: true
            }
            UiGlyph {
                visible: !tile.artwork
                anchors.centerIn: parent
                font.pixelSize: UiGlyph.Preview
                text: "\uE8A5"
            }
        }
        Label {
            id: footer
            objectName: "attachmentName-" + tile.position
            anchors { left: parent.left; right: parent.right; bottom: parent.bottom; margins: 7; bottomMargin: 4 }
            height: 26
            horizontalAlignment: Text.AlignHCenter
            verticalAlignment: Text.AlignVCenter
            text: tile.file.name
            textFormat: Text.PlainText
            elide: Text.ElideMiddle
            font.pixelSize: 13
        }
    }
    // 操作浮在预览上，不挤压图片或文件名。圆底隔开图片底色，点击范围比圆底稍大。
    component TileAction: GlyphButton {
        id: action
        width: 28; height: 28
        padding: 0
        glyphSize: UiGlyph.Indicator
        focusPolicy: Qt.TabFocus
        background: Item {
            Rectangle {
                anchors.centerIn: parent
                width: 22; height: width; radius: width / 2
                color: Qt.tint(action.palette.base, Qt.alpha(action.palette.accent,
                               action.down ? 0.22 : action.hovered || action.visualFocus ? 0.12 : 0))
                border.color: Qt.alpha(action.palette.text, 0.12)
            }
        }
    }
    Row {
        anchors { right: parent.right; top: parent.top; margins: 2 }
        visible: tile.showActions
        TileAction {
            id: download
            objectName: "downloadAttachment-" + tile.position
            visible: tile.hasExport
            glyph: "\uE896"
            label: qsTr("下载附件") + " · " + tile.file.name
            onClicked: tile.exportRequested()
        }
        TileAction {
            id: remove
            objectName: "removeAttachment-" + tile.position
            visible: !tile.readOnly
            glyph: "\uE711"
            label: qsTr("删除附件") + " · " + tile.file.name
            onClicked: tile.removeRequested()
        }
    }
}
