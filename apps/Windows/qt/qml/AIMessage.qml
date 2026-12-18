// 用户输入与模型回复均按纯文本排版。核对入口只绑定最新一份可核对的报告。
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Item {
    id: message
    required property string role
    required property string body
    required property int completed
    required property int unread
    required property bool canReview
    required property color ink
    signal reviewRequested()
    readonly property bool outgoing: role === "user" || role === "selection"
    readonly property bool selection: role === "selection"
    implicitHeight: content.implicitHeight

    ColumnLayout {
        id: content
        width: parent.width
        spacing: 12
        Rectangle {
            id: bubble
            readonly property int inset: message.outgoing ? 16 : 0
            Layout.alignment: message.outgoing ? Qt.AlignRight : Qt.AlignLeft
            Layout.preferredWidth: message.outgoing
                ? Math.min(message.width * 0.78, reply.implicitWidth + 2 * inset)
                : message.width
            Layout.minimumWidth: 0
            implicitHeight: reply.contentHeight + (message.outgoing ? 20 : 0)
            color: message.outgoing ? Qt.alpha(message.ink, 0.105) : "transparent"
            radius: 15
            TextEdit {
                id: reply
                objectName: message.outgoing ? "aiQuestion" : "aiReply"
                x: bubble.inset
                width: Math.max(1, parent.width - 2 * bubble.inset)
                anchors.verticalCenter: parent.verticalCenter
                readOnly: true
                selectByMouse: true
                textFormat: TextEdit.PlainText
                wrapMode: TextEdit.Wrap
                color: message.selection ? message.ink : palette.text
                font.pixelSize: message.selection ? 14 : 16
                font.weight: message.selection ? Font.DemiBold : Font.Normal
                text: message.body
            }
        }
        // 统计和核对入口与答复一起滚动，旧回复的计数不指向后来生成的报告。
        Rectangle {
            visible: message.role === "report"
            Layout.preferredWidth: Math.min(message.width, 460)
            implicitHeight: 54
            radius: 11
            color: Qt.alpha(palette.text, 0.022)
            border.color: Qt.alpha(palette.text, 0.085)
            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: 16
                anchors.rightMargin: 7
                spacing: 8
                UiGlyph { text: "\uE8FD"; color: message.ink }
                Label {
                    text: qsTr("已读 %1 篇").arg(message.completed)
                    font.weight: Font.DemiBold
                }
                Label {
                    visible: message.unread > 0
                    text: qsTr("·  %1 篇待补读").arg(message.unread)
                    color: Qt.alpha(palette.text, 0.65)
                }
                Item { Layout.fillWidth: true }
                Button {
                    id: showResult
                    objectName: "aiShowReport"
                    visible: message.canReview
                    enabled: !vault.busy
                    flat: true
                    text: qsTr("查看整理结果")
                    horizontalPadding: 10
                    onClicked: message.reviewRequested()
                    contentItem: RowLayout {
                        spacing: 6
                        Label { text: showResult.text; color: message.ink }
                        UiGlyph { text: "\uE76C"; font.pixelSize: 11; color: message.ink }
                    }
                }
            }
        }
    }
}
