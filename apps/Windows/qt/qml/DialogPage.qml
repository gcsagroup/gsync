// 两个独立模态窗口保留各自的 HWND、锁定处理和模态循环，使用与页内弹窗相同的可拖动标题栏。
import QtQuick
import QtQuick.Controls

Page {
    id: page
    padding: 20
    topPadding: 16
    font.family: "Microsoft YaHei UI"
    palette.accent: "#007665"
    header: DialogHeader {
        title: page.Window.window ? page.Window.window.title : ""
        inset: page.leftPadding
        movable: true
        onCloseRequested: page.Window.window.close()
    }
    Shortcut {
        sequence: "Escape"
        onActivated: page.Window.window.close()
    }
    background: Rectangle {
        color: Qt.rgba(page.palette.base.r, page.palette.base.g, page.palette.base.b, 1)
        border.color: Qt.alpha(page.palette.windowText, 0.18)
    }
}
