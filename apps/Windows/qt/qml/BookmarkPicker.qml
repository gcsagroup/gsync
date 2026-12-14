// 选择按完整网址保留，筛选与全选仅作用于当前结果，切换任务不会丢弃已选项。
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

ColumnLayout {
    id: picker
    required property var pages
    property string keyField: "url"
    property var selection: new Set()
    readonly property string query: filter.text.trim().toLowerCase()
    readonly property var matches: query ? pages.filter(p => p.title.toLowerCase().includes(query) || p.url.toLowerCase().includes(query)) : pages
    readonly property int matchedSelection: matches.reduce((count, page) => count + (selection.has(page[keyField]) ? 1 : 0), 0)
    spacing: 8

    function reset() {
        filter.clear();
        selection = new Set();
    }
    function selectRows(rows, checked) {
        const next = new Set(selection);
        for (const row of rows) {
            if (checked)
                next.add(row[keyField]);
            else
                next.delete(row[keyField]);
        }
        selection = next;
    }
    FormField {
        id: filter
        objectName: "webToolSearch"
        Layout.fillWidth: true
        leftPadding: 38
        placeholderText: qsTr("搜索名称或网址")
        Accessible.name: placeholderText
        UiGlyph {
            x: 13
            anchors.verticalCenter: parent.verticalCenter
            text: "\uE721"
            color: palette.placeholderText
        }
    }
    Surface {
        Layout.fillWidth: true
        Layout.fillHeight: true
        // 批选与逐项勾选位于同一列；搜索只影响本次全选的范围。
        CheckBox {
            id: all
            objectName: "webToolSelectAll"
            x: 5
            leftPadding: 5
            y: 3
            height: 32
            text: picker.query ? qsTr("全选结果") : qsTr("全选")
            enabled: picker.matches.length > 0
            checkState: !picker.matchedSelection ? Qt.Unchecked : picker.matchedSelection === picker.matches.length ? Qt.Checked : Qt.PartiallyChecked
            onClicked: picker.selectRows(picker.matches, picker.matchedSelection !== picker.matches.length)
        }
        Rectangle {
            x: 12
            y: 38
            width: parent.width - 24
            height: 1
            color: Qt.alpha(palette.text, 0.1)
        }
        ListView {
            boundsBehavior: Flickable.StopAtBounds
            id: list
            anchors.fill: parent
            anchors.margins: 5
            anchors.topMargin: 43
            clip: true
            model: picker.matches
            ScrollBar.vertical: ScrollBar {}
            delegate: CheckBox {
                id: row
                required property var modelData
                objectName: "webToolRow-" + modelData.url
                width: list.width
                height: 54
                leftPadding: 5
                rightPadding: 10
                text: modelData.title || modelData.url
                Accessible.name: text + " " + modelData.url
                checked: picker.selection.has(modelData[picker.keyField])
                onClicked: picker.selectRows([modelData], !picker.selection.has(modelData[picker.keyField]))
                contentItem: RowLayout {
                    spacing: 10
                    Item { implicitWidth: row.indicator.width }
                    BookmarkIcon { address: row.modelData.url }
                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 2
                        Label {
                            Layout.fillWidth: true
                            text: row.text
                            textFormat: Text.PlainText
                            font.weight: Font.DemiBold
                            elide: Text.ElideRight
                        }
                        Label {
                            Layout.fillWidth: true
                            text: row.modelData.url
                            visible: text !== row.text
                            textFormat: Text.PlainText
                            color: Qt.alpha(palette.text, 0.65)
                            font.pixelSize: 12
                            elide: Text.ElideMiddle
                        }
                    }
                }
                background: Rectangle {
                    radius: 6
                    color: Qt.alpha(row.palette.accent, row.down ? 0.15 : row.checked ? 0.09 : row.hovered ? 0.05 : 0)
                }
            }
        }
        Label {
            anchors.centerIn: parent
            visible: !picker.matches.length
            text: picker.pages.length ? qsTr("没有匹配的网页") : qsTr("收藏夹中还没有网址")
            color: Qt.alpha(palette.text, 0.65)
        }
    }
}
