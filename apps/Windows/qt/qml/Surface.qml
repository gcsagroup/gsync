// 卡片边框和填色跟随系统调色板。卡片本身不拦截鼠标与键盘事件。
import QtQuick
import QtQuick.Controls

Rectangle {
    radius: 10
    color: palette.base
    border.color: Qt.alpha(palette.windowText, 0.12)
    border.width: 1
}
