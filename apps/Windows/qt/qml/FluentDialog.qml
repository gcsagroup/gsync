// 弹层统一使用不透明表面与键盘焦点，确保 Esc 返回调用位置。
import QtQuick
import QtQuick.Controls

Dialog {
    id: popup
    focus: true
    background: Rectangle {
        color: popup.palette.window
        radius: 9
        border.color: Qt.alpha(popup.palette.windowText, 0.18)
    }
}
