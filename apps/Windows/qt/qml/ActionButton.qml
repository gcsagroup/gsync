// 表单动作沿用 Qt 按钮的键盘与读屏行为。常用编辑动作共享 Windows 字形，名称仍交给辅助技术。
import QtQuick
import QtQuick.Controls

Button {
    id: control
    enum Icon { NoIcon = 0, SaveIcon = 0xE74E, CancelIcon = 0xE711, ConfirmIcon = 0xE73E,
                DeleteIcon = 0xE74D, CopyIcon = 0xE8C8, BackIcon = 0xE72B, RestoreIcon = 0xE7A7,
                HomeIcon = 0xE80F, ExportIcon = 0xE896, StartIcon = 0xE768, StopIcon = 0xE71A,
                BrowserIcon = 0xE774, LinkIcon = 0xE71B, RetryIcon = 0xE72C, KeyIcon = 0xE8D7 }
    property int actionIcon: ActionButton.NoIcon
    property bool compact: false
    Accessible.name: text
    display: actionIcon ? AbstractButton.IconOnly : AbstractButton.TextOnly
    horizontalPadding: actionIcon ? 0 : compact ? 12 : 18
    leftPadding: horizontalPadding
    rightPadding: horizontalPadding
    topPadding: 0
    bottomPadding: 0
    implicitWidth: actionIcon ? implicitHeight : Math.max(compact ? 0 : 76, implicitContentWidth + leftPadding + rightPadding)
    implicitHeight: compact ? UiSize.Compact : UiSize.Form
    topInset: 0
    bottomInset: 0
    leftInset: 0
    rightInset: 0
    font.pixelSize: 14
    font.weight: highlighted ? Font.DemiBold : Font.Medium
    contentItem: UiGlyph {
        text: control.actionIcon ? String.fromCharCode(control.actionIcon) : control.text
        font.family: control.actionIcon ? symbolFamily : control.font.family
        font.pixelSize: control.actionIcon ? UiGlyph.Action : control.font.pixelSize
        font.weight: control.actionIcon ? Font.Normal : control.font.weight
        textFormat: Text.PlainText
        color: !control.enabled ? control.palette.placeholderText : control.highlighted ? "white" : control.palette.buttonText
        horizontalAlignment: Text.AlignHCenter
        verticalAlignment: Text.AlignVCenter
        elide: Text.ElideRight
    }
    background: Rectangle {
        radius: 7
        readonly property color fill: control.highlighted && control.enabled ? control.palette.accent : control.palette.base
        color: control.down ? Qt.tint(fill, Qt.alpha(control.palette.text, 0.12))
                            : control.hovered ? Qt.tint(fill, Qt.alpha(control.highlighted ? "white" : control.palette.accent, 0.08))
                                              : control.flat ? "transparent" : fill
        border.width: control.highlighted || control.flat ? 0 : 1
        border.color: Qt.alpha(control.palette.text, control.hovered ? 0.25 : 0.17)
    }
}
