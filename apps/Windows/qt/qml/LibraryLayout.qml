// 两个资料页共享导航宽度、搜索位置和空状态。具体页面持有选择与草稿，换页时随页面释放。
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

RowLayout {
    id: layout
    property alias title: heading.text
    property alias command: tools.data
    property alias search: filter
    property alias navigation: browser.data
    property alias detail: pane.data
    property string emptyText
    required property string emptyGlyph
    required property bool trash
    anchors.fill: parent
    anchors.margins: 20
    spacing: 20

    ColumnLayout {
        // 预留右侧就地编辑所需宽度，长标题与用户名只在列表内截断。
        Layout.preferredWidth: Math.min(264, Math.round(layout.width * 0.32))
        Layout.maximumWidth: Layout.preferredWidth
        Layout.fillHeight: true
        spacing: 12
        RowLayout {
            Layout.fillWidth: true
            Layout.minimumHeight: 48
            Label {
                id: heading
                objectName: "libraryTitle"
                Layout.fillWidth: true
                font.pixelSize: 24
                font.bold: true
                elide: Text.ElideRight
            }
            Row { id: tools }
        }
        FormField {
            id: filter
            Layout.fillWidth: true
            leftPadding: 38
            Accessible.name: placeholderText
            UiGlyph {
                x: 13
                anchors.verticalCenter: parent.verticalCenter
                text: "\uE721"
                color: palette.placeholderText
            }
        }
        ColumnLayout {
            id: browser
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: 10
        }
    }
    Rectangle {
        Layout.fillHeight: true
        implicitWidth: 1
        color: Qt.alpha(palette.text, 0.08)
    }
    Item {
        id: pane
        objectName: "libraryPane"
        Layout.fillWidth: true
        Layout.fillHeight: true
        // 空提示相对可见区域定位，不跟随列表的滚动偏移，也不参与详情布局。
        Column {
            objectName: "libraryEmpty"
            visible: !!layout.emptyText
            anchors.centerIn: parent
            spacing: 14
            Rectangle {
                width: 68
                height: width
                radius: width / 2
                anchors.horizontalCenter: parent.horizontalCenter
                color: Qt.alpha(palette.accent, 0.07)
                UiGlyph {
                    anchors.centerIn: parent
                    visible: !recycle.visible
                    font.pixelSize: UiGlyph.Preview
                    text: filter.text.trim() ? "\uE721" : layout.emptyGlyph
                    color: palette.accent
                }
                UiSymbolImage {
                    id: recycle
                    anchors.centerIn: parent
                    visible: layout.trash && !filter.text.trim()
                    source: "qrc:/icons/recycle-view.svg"
                    sourceSize: Qt.size(32, 32)
                    width: 32
                    height: 32
                    color: palette.accent
                }
            }
            Label {
                text: layout.emptyText
                font.pixelSize: 15
                color: Qt.alpha(palette.text, 0.65)
            }
        }
    }
}
