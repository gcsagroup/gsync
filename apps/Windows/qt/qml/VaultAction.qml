// 首页卡片展开一行用途说明，解锁页的同一操作使用横向布局。整张卡片只有一个按键与点击目标。
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Button {
    id: action
    required property url artwork
    property string description
    readonly property bool expanded: description.length > 0
    Layout.fillWidth: true
    Layout.preferredWidth: 1
    implicitHeight: expanded ? 160 : 62
    // Fluent 主题分别设置四边内距，只指定 padding 会让文字贴近卡片下沿。
    leftPadding: expanded ? 22 : 16
    rightPadding: leftPadding
    topPadding: expanded ? 18 : 0
    bottomPadding: expanded ? 21 : 0
    leftInset: 0
    rightInset: 0
    topInset: 0
    bottomInset: 0
    hoverEnabled: true
    Accessible.name: text
    Accessible.description: description
    HoverHandler { cursorShape: Qt.PointingHandCursor }
    contentItem: Item {
        Image {
            id: symbol
            objectName: "vaultActionIcon"
            anchors.left: parent.left
            anchors.top: action.expanded ? parent.top : undefined
            anchors.verticalCenter: action.expanded ? undefined : parent.verticalCenter
            width: action.expanded ? 48 : 30
            height: width
            source: action.artwork
            sourceSize: Qt.size(width * Screen.devicePixelRatio, height * Screen.devicePixelRatio)
            Accessible.ignored: true
        }
        Column {
            objectName: "vaultActionLabels"
            anchors.left: action.expanded ? parent.left : symbol.right
            anchors.leftMargin: action.expanded ? 0 : 12
            anchors.right: action.expanded ? parent.right : arrow.left
            anchors.bottom: action.expanded ? parent.bottom : undefined
            anchors.verticalCenter: action.expanded ? undefined : parent.verticalCenter
            spacing: 5
            Label {
                width: parent.width
                text: action.text
                font.pixelSize: action.expanded ? 18 : 15
                font.weight: Font.DemiBold
                elide: Text.ElideRight
            }
            Label {
                width: parent.width
                visible: action.expanded
                text: action.description
                color: Qt.alpha(action.palette.text, 0.66)
                font.pixelSize: 14
                elide: Text.ElideRight
            }
        }
        UiGlyph {
            id: arrow
            anchors.right: parent.right
            anchors.verticalCenter: symbol.verticalCenter
            text: action.expanded ? "\uE72A" : "\uE76C"
            font.pixelSize: action.expanded ? UiGlyph.Action : UiGlyph.Indicator
            color: action.hovered ? action.palette.accent : Qt.alpha(action.palette.text, 0.5)
        }
    }
    background: VaultCard {
        radius: action.expanded ? 14 : 10
        hovered: action.hovered
        pressed: action.down
    }
}
