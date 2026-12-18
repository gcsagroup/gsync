// 选择与核对收藏时，下拉列表挂在窗口遮罩上。仅淡入淡出，避免弹窗缩放让二者错位。
import QtQuick
import QtQuick.Controls

FluentDialog {
    parent: Overlay.overlay
    anchors.centerIn: parent
    modal: true
    width: Math.min(624, parent.width - 40)
    height: Math.min(526, parent.height - 40)
    enter: Transition { NumberAnimation { property: "opacity"; from: 0; to: 1; duration: 83 } }
    exit: Transition { NumberAnimation { property: "opacity"; from: 1; to: 0; duration: 83 } }
}
