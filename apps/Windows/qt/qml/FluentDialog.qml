// 弹层统一使用不透明表面与键盘焦点，确保 Esc 返回调用位置。
import QtQuick
import QtQuick.Controls

Dialog {
    id: popup
    focus: true
    property bool closeEnabled: true
    padding: 20
    topPadding: 16
    header: DialogHeader {
        title: popup.title
        inset: popup.leftPadding
        closeEnabled: popup.closeEnabled
        onCloseRequested: popup.reject()
    }
    // 自绘背景不包含原生阴影贴图，无需为阴影向外扩展弹层边界。
    leftInset: 0
    rightInset: 0
    topInset: 0
    bottomInset: 0
    background: Rectangle {
        // Fluent 的 base 可带透明度。弹窗表面需完整遮住底层的表单和文字。
        color: Qt.rgba(popup.palette.base.r, popup.palette.base.g, popup.palette.base.b, 1)
        radius: 9
        border.color: Qt.alpha(popup.palette.windowText, 0.18)
    }
}
