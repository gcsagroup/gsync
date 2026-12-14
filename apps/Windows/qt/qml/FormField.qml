// 单行输入统一内边距和轮廓，保留 Qt 的输入法、选区和密码回显行为。
import QtQuick
import QtQuick.Controls

TextField {
    id: field
    property bool plain: false
    // 固定建议宽度，粘贴长地址或切换明文时由输入框内部滚动。
    implicitWidth: 180
    implicitHeight: plain ? Math.ceil(contentHeight) + 2 : UiSize.Form
    leftInset: 0
    rightInset: 0
    topInset: 0
    bottomInset: 0
    leftPadding: 13
    rightPadding: 13
    topPadding: 0
    bottomPadding: 0
    verticalAlignment: TextInput.AlignVCenter
    font.pixelSize: 14
    color: palette.text
    placeholderTextColor: Qt.alpha(palette.text, 0.57)
    background: Rectangle {
        visible: !field.plain
        radius: 7
        color: Qt.tint(field.palette.base, Qt.alpha(field.palette.text, field.enabled && !field.readOnly ? 0.018 : 0.055))
        border.color: Qt.alpha(field.palette.text, field.enabled && field.hovered ? 0.32 : 0.20)
    }
}
