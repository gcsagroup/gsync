// 本地路径按 Windows 习惯显示，WebDAV 地址不改写。省略只影响静态文字，选择和复制始终使用完整内容。
import QtQuick
import QtQuick.Controls
import "PathDisplay.js" as Paths

FormField {
    id: path
    required property string location
    text: Paths.nativePath(location)
    // 手工输入可能使用正斜杠。展示、提交和已加载目录的比较必须使用同一种表示。
    readonly property string nativeText: Paths.nativePath(text)
    readonly property bool matchesLocation: nativeText === Paths.nativePath(location)
    readOnly: true
    selectByMouse: true
    leftPadding: plain ? 0 : 13
    rightPadding: leftPadding
    font.pixelSize: plain ? 13 : 14
    color: activeFocus || !text ? palette.text : "transparent"
    FontMetrics { id: metrics; font: path.font }
    Label {
        objectName: "pathCaption"
        anchors.fill: parent
        anchors.leftMargin: path.leftPadding
        anchors.rightMargin: path.rightPadding
        verticalAlignment: Text.AlignVCenter
        visible: !path.activeFocus
        text: Paths.compactPath(path.nativeText, width, value => metrics.advanceWidth(value))
        textFormat: Text.PlainText
        font: path.font
        color: Qt.alpha(path.palette.text, path.plain ? 0.68 : 0.9)
        elide: Text.ElideMiddle
        Accessible.ignored: true
    }
}
