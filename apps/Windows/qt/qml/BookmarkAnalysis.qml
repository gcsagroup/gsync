// 收藏摘要与逐项引文共用一套排版。切换条目后收起原文，避免继承上一篇的阅读位置。
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

ColumnLayout {
    id: panel
    required property var analysis
    property bool expanded: false
    readonly property bool complete: analysis?.status === "complete"
    spacing: 8
    onAnalysisChanged: expanded = false

    Repeater {
        model: panel.complete ? [panel.analysis.summary].concat(panel.analysis.points || []) : []
        ColumnLayout {
            id: claim
            required property int index
            required property string modelData
            Layout.fillWidth: true
            spacing: 6
            Label {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                textFormat: Text.PlainText
                lineHeight: 1.18
                text: (claim.index ? "•  " : "") + claim.modelData
            }
            Rectangle {
                Layout.fillWidth: true
                implicitHeight: excerpt.implicitHeight + 16
                visible: panel.expanded && !!excerpt.text
                color: Qt.alpha(palette.accent, 0.055)
                radius: 5
                Label {
                    id: excerpt
                    x: 12; y: 8; width: parent.width - 24
                    wrapMode: Text.Wrap
                    textFormat: Text.PlainText
                    color: Qt.alpha(palette.text, 0.78)
                    lineHeight: 1.18
                    text: (claim.index ? panel.analysis?.pointQuotes?.[claim.index - 1] : panel.analysis?.summaryQuotes)
                          ?.map(s => "“" + s + "”").join("\n") || ""
                }
            }
        }
    }
    DialogAction {
        objectName: "aiToggleEvidence"
        visible: panel.complete
        flat: true
        horizontalPadding: 6
        implicitHeight: 30
        actionIcon: panel.expanded ? 0xE70E : 0xE70D
        text: panel.expanded ? qsTr("收起原文") : qsTr("查看原文依据")
        onClicked: panel.expanded = !panel.expanded
    }
    Label {
        Layout.fillWidth: true
        visible: panel.analysis?.status === "pending"
        text: panel.analysis?.reason || qsTr("待补读")
        textFormat: Text.PlainText
        wrapMode: Text.Wrap
    }
}
