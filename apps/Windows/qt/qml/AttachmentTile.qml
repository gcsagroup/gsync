// 附件卡显示内存缩略图或系统类型图标。卡片复用时先丢弃旧图，锁库后不保留 Qt 图片缓存。
import QtQuick
import QtQuick.Controls

Control {
    id: tile
    required property var file
    required property string owner
    required property int position
    required property bool readOnly
    readonly property bool hasExport: !!file.id && !file.source
    readonly property bool showRemove: !readOnly && (pointer.hovered || visualFocus || download.visualFocus || remove.visualFocus)
    property double request: 0
    property string artwork: ""
    property bool thumbnail: false
    function reload() {
        artwork = ""
        thumbnail = false
        request = vault.opened && file ? vault.requestAttachmentPreview(owner, file.id || "", file.name, file.source || "") : 0
    }
    // 同一帧设置 owner 和 file 只需一次请求，销毁卡片也会撤销尚未执行的定时器。
    Timer { id: previewTimer; interval: 0; running: true; onTriggered: tile.reload() }
    onFileChanged: if (previewTimer) previewTimer.restart()
    onOwnerChanged: if (previewTimer) previewTimer.restart()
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
        color: tile.showRemove ? Qt.tint(palette.base, Qt.alpha(palette.accent, 0.045)) : palette.base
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
            Label {
                visible: !tile.artwork
                anchors.centerIn: parent
                font.family: "Segoe MDL2 Assets"
                font.pixelSize: 29
                color: palette.accent
                text: "\uE8A5"
            }
        }
        Item {
            id: footer
            anchors { left: parent.left; right: parent.right; bottom: parent.bottom; margins: 4 }
            height: 26
            Label {
                objectName: "attachmentName-" + tile.position
                anchors.left: parent.left
                anchors.leftMargin: 3
                anchors.right: download.visible ? download.left : parent.right
                anchors.verticalCenter: parent.verticalCenter
                horizontalAlignment: download.visible ? Text.AlignLeft : Text.AlignHCenter
                text: tile.file.name
                textFormat: Text.PlainText
                elide: Text.ElideMiddle
                font.pixelSize: 13
            }
            GlyphButton {
                id: download
                objectName: "downloadAttachment-" + tile.position
                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                width: 26; height: 26
                visible: tile.hasExport
                glyph: "\uE896"
                label: qsTr("下载附件") + " · " + tile.file.name
                onClicked: tile.exportRequested()
            }
        }
    }
    GlyphButton {
        id: remove
        objectName: "removeAttachment-" + tile.position
        anchors.right: parent.right
        anchors.rightMargin: 3
        width: 28; height: 28
        leftPadding: 0; rightPadding: 0; topPadding: 0; bottomPadding: 0
        anchors.top: parent.top
        anchors.topMargin: 3
        visible: tile.showRemove
        glyph: "\uE711"
        glyphSize: 10
        label: qsTr("删除附件") + " · " + tile.file.name
        onClicked: tile.removeRequested()
        // 缩略图上只画小圆底，实际点击区域仍覆盖整个角落。
        background: Item {
            Rectangle {
                anchors.centerIn: parent
                width: 18; height: width; radius: width / 2
                color: remove.hovered ? Qt.tint(remove.palette.base, Qt.alpha(remove.palette.text, 0.09)) : remove.palette.base
                border.color: Qt.alpha(remove.palette.text, 0.12)
            }
        }
    }
}
