// 用户输入与模型回复均按纯文本排版。核对入口只绑定最新一份可核对的报告。
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Item {
    id: message
    required property string role
    required property string body
    required property string heading
    required property string details
    required property bool expanded
    required property bool canReview
    required property color ink
    signal reviewRequested()
    signal toggleActivity()
    readonly property bool outgoing: role === "user" || role === "selection"
    readonly property bool selection: role === "selection"
    implicitHeight: content.implicitHeight

    ColumnLayout {
        id: content
        width: parent.width
        spacing: 6
        // 把操作放在它产生的回答之前。普通问答不创建折叠控件，大批量标题仅在展开时排版。
        Loader {
            active: !!message.heading
            visible: active
            Layout.fillWidth: true
            Layout.minimumWidth: 0
            sourceComponent: ColumnLayout {
                spacing: 4
                AbstractButton {
                    id: toggle
                    objectName: "aiActivityToggle"
                    implicitHeight: 26
                    implicitWidth: contentItem.implicitWidth
                    text: message.heading
                    checked: message.expanded
                    checkable: true
                    onClicked: message.toggleActivity()
                    Accessible.description: message.expanded ? qsTr("收起明细") : qsTr("展开明细")
                    HoverHandler { cursorShape: Qt.PointingHandCursor }
                    contentItem: RowLayout {
                        spacing: 6
                        Label {
                            id: headingText
                            text: toggle.text
                            font.pixelSize: 14
                            color: toggle.hovered || toggle.visualFocus ? palette.text : Qt.alpha(palette.text, 0.63)
                        }
                        UiGlyph {
                            text: message.expanded ? "\uE70D" : "\uE76C"
                            font.pixelSize: UiGlyph.Micro
                            color: headingText.color
                        }
                    }
                }
                RowLayout {
                    visible: message.expanded
                    Layout.fillWidth: true
                    Layout.leftMargin: 4
                    Layout.bottomMargin: 4
                    spacing: 12
                    Rectangle {
                        Layout.fillHeight: true
                        implicitWidth: 1
                        color: Qt.alpha(palette.text, 0.15)
                    }
                    Label {
                        objectName: "aiActivityDetails"
                        Layout.fillWidth: true
                        Layout.minimumWidth: 0
                        text: message.expanded ? message.details : ""
                        font.pixelSize: 13
                        color: Qt.alpha(palette.text, 0.72)
                        textFormat: Text.PlainText
                        wrapMode: Text.Wrap
                        lineHeight: 1.45
                    }
                }
            }
        }
        Rectangle {
            id: bubble
            visible: !!message.body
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
        // 阅读状态先出现。只有最新一条报告的正文完整显示后，才在末尾提供核对入口。
        Loader {
            active: message.canReview
            visible: active
            Layout.alignment: Qt.AlignLeft
            sourceComponent: AbstractButton {
                id: showResult
                objectName: "aiShowReport"
                enabled: !vault.busy
                implicitHeight: 26
                implicitWidth: contentItem.implicitWidth
                text: qsTr("查看整理结果")
                onClicked: message.reviewRequested()
                HoverHandler { cursorShape: Qt.PointingHandCursor }
                contentItem: Label {
                    text: showResult.text
                    font.pixelSize: 14
                    font.underline: showResult.hovered || showResult.visualFocus
                    verticalAlignment: Text.AlignVCenter
                    color: message.ink
                }
            }
        }
    }
}
