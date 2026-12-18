// 分类草稿以收藏 ID 保存。查看另一篇文章、原文或跨篇归纳都不会改变已勾选的移动项。
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

ColumnLayout {
    id: review
    required property var report
    property var edits: ({})
    // 写入顺序决定新目录和移动后条目的位置。反向勾选或修改目标也沿用预览顺序。
    readonly property var selected: rows.map(row => edits[row.id]).filter(e => e?.checked)
    readonly property var folders: (report?.folders || []).concat([{id: "", name: qsTr("新建文件夹")}])
    readonly property var rows: report?.rows || []
    readonly property var complete: rows.filter(r => r.analysis?.status === "complete")
    readonly property var article: rows[list.currentIndex] || null
    readonly property var draft: article ? (edits[article.id] || article) : null
    signal locate(string id)
    spacing: 14

    function change(row, patch) {
        const entry = Object.assign({id: row.id, revision: row.revision, destination: row.destination,
                                     newFolder: row.newFolder, checked: false}, edits[row.id] || {}, patch)
        entry.folderRevision = folders.find(f => f.id === entry.destination)?.revision || ""
        edits = Object.assign({}, edits, {[row.id]: entry})
    }
    onReportChanged: {
        edits = ({})
        sections.currentIndex = 0
        list.currentIndex = 0
    }
    RowLayout {
        Layout.fillWidth: true
        TabBar {
            id: sections
            spacing: 8
            background: Item {}
            TabButton { objectName: "aiOpenReview"; width: implicitWidth; text: qsTr("分类建议") }
            TabButton { objectName: "aiOpenDigest"; width: implicitWidth; text: qsTr("跨篇归纳") }
        }
        Item { Layout.fillWidth: true }
        Label {
            color: Qt.alpha(palette.text, 0.7)
            text: qsTr("已读 %1 篇").arg(review.complete.length) +
                  (review.rows.length > review.complete.length ? qsTr("  ·  待读 %1 篇").arg(review.rows.length - review.complete.length) : "")
        }
    }
    RowLayout {
        visible: sections.currentIndex === 0
        spacing: 18
        Layout.fillWidth: true
        Layout.fillHeight: true
        Rectangle {
            Layout.fillHeight: true
            Layout.preferredWidth: Math.min(218, review.width * 0.30)
            color: Qt.alpha(palette.text, 0.035)
            radius: 8
            ListView {
                boundsBehavior: Flickable.StopAtBounds
                id: list
                anchors.fill: parent
                anchors.margins: 6
                clip: true
                spacing: 3
                model: review.rows
                ScrollBar.vertical: ScrollBar {}
                delegate: ItemDelegate {
                    id: row
                    required property int index
                    required property var modelData
                    readonly property bool ready: modelData.analysis?.status === "complete"
                    objectName: "aiArticle-" + modelData.id
                    width: list.width
                    height: 55
                    horizontalPadding: 8
                    text: modelData.title || modelData.url
                    onClicked: list.currentIndex = index
                    background: Rectangle {
                        radius: 6
                        color: Qt.alpha(row.palette.accent, row.ListView.isCurrentItem ? 0.12 : row.hovered ? 0.06 : 0)
                    }
                    contentItem: RowLayout {
                        spacing: 5
                        Item {
                            implicitWidth: 28
                            implicitHeight: 32
                            CheckBox {
                                objectName: "aiMove-" + row.modelData.id
                                anchors.centerIn: parent
                                width: 28; height: 32
                                padding: 4
                                visible: row.ready
                                checked: !!review.edits[row.modelData.id]?.checked
                                Accessible.name: qsTr("移动 %1").arg(row.text)
                                onClicked: { list.currentIndex = row.index; review.change(row.modelData, {checked: checked}) }
                            }
                            UiGlyph {
                                visible: !row.ready
                                anchors.centerIn: parent
                                text: "\uE823"
                                color: Qt.alpha(palette.text, 0.62)
                            }
                        }
                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 2
                            Label {
                                Layout.fillWidth: true
                                text: row.text
                                elide: Text.ElideRight
                                textFormat: Text.PlainText
                                font.weight: row.ListView.isCurrentItem ? Font.DemiBold : Font.Normal
                            }
                            Label {
                                Layout.fillWidth: true
                                font.pixelSize: 12
                                textFormat: Text.PlainText
                                elide: Text.ElideMiddle
                                color: Qt.alpha(palette.text, 0.67)
                                text: row.ready ? String(row.modelData.url || "").replace(/^https?:\/\/([^/]+).*$/i, "$1") : qsTr("待补读")
                            }
                        }
                    }
                }
            }
        }
        BoundedScrollView {
            id: detail
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            contentWidth: availableWidth
            Connections {
                target: review
                function onArticleChanged() {
                    const view = detail.contentItem as Flickable
                    if (view) view.contentY = 0
                }
            }
            ColumnLayout {
                width: detail.availableWidth - 10
                spacing: 10
                RowLayout {
                    Layout.fillWidth: true
                    BookmarkIcon { address: review.article?.url || ""; fetchIcon: false }
                    Label {
                        Layout.fillWidth: true
                        font.pixelSize: 19; font.weight: Font.DemiBold
                        wrapMode: Text.Wrap
                        textFormat: Text.PlainText
                        text: review.article?.title || review.article?.url || ""
                    }
                    GlyphButton {
                        label: qsTr("定位收藏")
                        glyph: "\uE773"
                        enabled: !!review.article
                        onClicked: review.locate(review.article.id)
                    }
                }
                Label {
                    font.weight: Font.DemiBold
                    text: review.article?.cached ? qsTr("内容摘要 · 已缓存")
                        : review.article?.analysis?.status === "complete" ? qsTr("内容摘要") : qsTr("待补读")
                }
                BookmarkAnalysis { Layout.fillWidth: true; analysis: review.article?.analysis || null }
                Label {
                    visible: !!text
                    Layout.fillWidth: true
                    text: review.article?.error || ""
                    textFormat: Text.PlainText
                    wrapMode: Text.Wrap
                }
                Rectangle {
                    visible: classification.visible
                    Layout.fillWidth: true
                    implicitHeight: 1
                    color: Qt.alpha(palette.text, 0.1)
                }
                ColumnLayout {
                    id: classification
                    visible: review.article?.analysis?.status === "complete"
                    Layout.fillWidth: true
                    spacing: 8
                    Label { text: qsTr("移至文件夹"); font.weight: Font.DemiBold }
                    RowLayout {
                        Layout.fillWidth: true
                        BoundedComboBox {
                            objectName: "aiDestination"
                            Layout.fillWidth: true
                            Layout.preferredWidth: 1
                            model: review.folders
                            textRole: "name"
                            currentIndex: review.folders.findIndex(f => f.id === review.draft?.destination)
                            onActivated: index => review.change(review.article, {destination: review.folders[index].id,
                                newFolder: review.folders[index].id ? "" : review.article.newFolder})
                        }
                        FormField {
                            Layout.fillWidth: true
                            Layout.preferredWidth: 1
                            objectName: "aiNewFolder"
                            visible: !review.draft?.destination
                            placeholderText: qsTr("新文件夹名称")
                            text: review.draft?.newFolder || ""
                            onTextEdited: review.change(review.article, {newFolder: text})
                        }
                    }
                    Label {
                        visible: !!text
                        Layout.fillWidth: true
                        text: review.article?.reason || ""
                        textFormat: Text.PlainText
                        wrapMode: Text.Wrap
                        lineHeight: 1.15
                        color: Qt.alpha(palette.text, 0.7)
                    }
                }
            }
        }
    }
    AIDigest {
        Layout.fillWidth: true
        Layout.fillHeight: true
        visible: sections.currentIndex === 1
        report: review.report
        complete: review.complete
        onLocate: id => review.locate(id)
    }
}
