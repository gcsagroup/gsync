// 跨篇归纳在结果页内阅读。每个结论单独展开来源，来源按钮按收藏 ID 定位。
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

ScrollView {
    id: digest
    objectName: "aiDigestBody"
    required property var report
    required property var complete
    signal locate(string id)
    clip: true
    contentWidth: availableWidth
    ColumnLayout {
        width: digest.availableWidth - 12
        spacing: 16
        Label {
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            textFormat: Text.PlainText
            visible: !!text
            text: digest.report?.digestError || (digest.complete.length === 1 || digest.report?.digest?.themes?.length
                  || digest.report?.digest?.differences?.length ? "" : qsTr("本次没有可归纳的共同点或差异。"))
        }
        Label {
            visible: digest.complete.length === 1
            Layout.fillWidth: true
            textFormat: Text.PlainText
            wrapMode: Text.Wrap
            font.weight: Font.DemiBold
            text: digest.complete[0]?.title || ""
        }
        BookmarkAnalysis {
            Layout.fillWidth: true
            visible: digest.complete.length === 1
            analysis: visible ? digest.complete[0].analysis : null
        }
        Repeater {
            model: ["themes", "differences"]
            ColumnLayout {
                id: section
                required property string modelData
                readonly property var points: digest.report?.digest?.[modelData] || []
                Layout.fillWidth: true
                visible: points.length > 0
                spacing: 8
                Label {
                    font.pixelSize: 16
                    font.weight: Font.DemiBold
                    text: section.modelData === "themes" ? qsTr("共同点") : qsTr("结论差异")
                }
                Repeater {
                    model: section.points
                    Surface {
                        id: point
                        required property int index
                        required property var modelData
                        property bool expanded: false
                        Layout.fillWidth: true
                        implicitHeight: body.implicitHeight + 24
                        color: Qt.tint(palette.base, Qt.alpha(palette.text, 0.022))
                        ColumnLayout {
                            id: body
                            x: 14; y: 12; width: parent.width - 28
                            spacing: 6
                            Label {
                                Layout.fillWidth: true
                                lineHeight: 1.18
                                wrapMode: Text.Wrap
                                textFormat: Text.PlainText
                                text: point.modelData.text
                            }
                            DialogAction {
                                objectName: "aiDigestSources-" + section.modelData + "-" + point.index
                                visible: point.modelData.quotes.length > 0
                                flat: true
                                implicitHeight: 30
                                horizontalPadding: 6
                                text: point.expanded ? qsTr("收起来源") : qsTr("查看来源（%1）").arg(point.modelData.quotes.length)
                                actionIcon: point.expanded ? 0xE70E : 0xE70D
                                onClicked: point.expanded = !point.expanded
                            }
                            Repeater {
                                model: point.expanded ? point.modelData.quotes : []
                                ColumnLayout {
                                    id: quote
                                    required property var modelData
                                    Layout.fillWidth: true
                                    spacing: 4
                                    Rectangle { Layout.fillWidth: true; implicitHeight: 1; color: Qt.alpha(palette.text, 0.10) }
                                    ItemDelegate {
                                        id: source
                                        objectName: "aiDigestSource-" + quote.modelData.id
                                        Layout.fillWidth: true
                                        implicitHeight: 30
                                        horizontalPadding: 0
                                        text: digest.report?.rows.find(r => r.id === quote.modelData.id)?.title || qsTr("来源收藏")
                                        contentItem: RowLayout {
                                            spacing: 6
                                            Label { text: source.text; Layout.maximumWidth: source.width - 34; elide: Text.ElideRight; textFormat: Text.PlainText; color: palette.accent; font.weight: Font.DemiBold }
                                            Label { text: "\uE8A7"; font.family: "Segoe MDL2 Assets"; color: palette.accent; font.pixelSize: 12 }
                                            Item { Layout.fillWidth: true }
                                        }
                                        onClicked: digest.locate(quote.modelData.id)
                                    }
                                    Label {
                                        Layout.fillWidth: true
                                        Layout.bottomMargin: 6
                                        color: Qt.alpha(palette.text, 0.78)
                                        lineHeight: 1.18
                                        wrapMode: Text.Wrap
                                        textFormat: Text.PlainText
                                        text: "“" + quote.modelData.text + "”"
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
    }
}
