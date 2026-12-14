// 每个网址的状态与资源问题放在同一行组；输出目录来自本次任务，允许选中复制。
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

ColumnLayout {
    id: panel
    required property var rows
    required property string directory
    property bool openFailed: false
    onDirectoryChanged: openFailed = false
    spacing: 8
    Label {
        visible: !!panel.directory
        text: qsTr("保存位置")
    }
    RowLayout {
        visible: !!panel.directory
        Layout.fillWidth: true
        FormField {
            id: path
            Layout.fillWidth: true
            text: panel.directory
            Accessible.name: qsTr("保存位置")
            readOnly: true
            selectByMouse: true
            // 静止时同时显示盘符和批次名称；鼠标仍可在原输入控件里选择完整路径。
            color: activeFocus ? palette.text : "transparent"
            Label {
                anchors.fill: parent
                anchors.leftMargin: path.leftPadding
                anchors.rightMargin: path.rightPadding
                verticalAlignment: Text.AlignVCenter
                visible: !path.activeFocus
                text: path.text
                textFormat: Text.PlainText
                elide: Text.ElideMiddle
            }
        }
        ActionButton {
            objectName: "webOpenDirectory"
            text: qsTr("打开文件夹")
            onClicked: panel.openFailed = !systemUi.openFolder(panel.directory)
        }
    }
    Label {
        visible: panel.openFailed
        text: qsTr("无法打开该目录，可复制上方路径。")
    }
    Surface {
        Layout.fillWidth: true
        Layout.fillHeight: true
        ListView {
            boundsBehavior: Flickable.StopAtBounds
            id: results
            anchors.fill: parent
            anchors.margins: 10
            clip: true
            spacing: 8
            model: panel.rows
            ScrollBar.vertical: ScrollBar {}
            delegate: ColumnLayout {
                required property var modelData
                id: row
                property bool expanded: false
                width: results.width - 10
                spacing: 3
                Label {
                    Layout.fillWidth: true
                    text: row.modelData.title || row.modelData.url
                    font.weight: Font.DemiBold
                    textFormat: Text.PlainText
                    elide: Text.ElideRight
                }
                Label {
                    Layout.fillWidth: true
                    text: row.modelData.url
                    textFormat: Text.PlainText
                    color: Qt.alpha(palette.text, 0.65)
                    elide: Text.ElideMiddle
                }
                Label {
                    Layout.fillWidth: true
                    objectName: "webResultStatus-" + row.modelData.url
                    text: row.modelData.status
                    color: row.modelData.succeeded ? palette.accent : palette.text
                    textFormat: Text.PlainText
                    wrapMode: Text.WrapAnywhere
                }
                ActionButton {
                    visible: row.modelData.issues.length > 0
                    compact: true
                    text: row.expanded ? qsTr("收起资源详情") : qsTr("资源问题（%1）").arg(row.modelData.issues.length)
                    onClicked: row.expanded = !row.expanded
                }
                Label {
                    visible: row.expanded
                    Layout.fillWidth: true
                    text: row.expanded ? row.modelData.issues.join("\n") : ""
                    textFormat: Text.PlainText
                    wrapMode: Text.WrapAnywhere
                }
                Rectangle {
                    Layout.topMargin: 4
                    Layout.fillWidth: true
                    implicitHeight: 1
                    color: Qt.alpha(palette.text, 0.08)
                }
            }
        }
    }
}
