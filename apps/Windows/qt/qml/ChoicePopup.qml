// 普通下拉框和可手输的模型选择器共用浮层。列表的选中值与键盘导航由各自的输入控件管理。
import QtQuick
import QtQuick.Controls

Popup {
    id: panel
    required property Item field
    readonly property alias options: list
    readonly property int gap: 5
    readonly property int maxRows: 7
    property real fieldTop: 0
    readonly property real spaceBelow: field.Window.height - fieldTop - field.height - gap - margins
    readonly property real spaceAbove: fieldTop - (field.ApplicationWindow.window?.menuBar?.height ?? 0) - gap - margins
    readonly property int desiredRows: Math.min(maxRows, list.count)
    readonly property bool above: spaceBelow < desiredRows * UiSize.Compact + topPadding + bottomPadding
                                  && spaceAbove > spaceBelow
    readonly property int availableRows: Math.max(1, Math.floor(((above ? spaceAbove : spaceBelow)
                                              - topPadding - bottomPadding) / UiSize.Compact))

    parent: field
    width: field.width
    height: Math.min(desiredRows, availableRows) * UiSize.Compact + topPadding + bottomPadding
    y: above ? -height - gap : field.height + gap
    margins: 8
    leftPadding: 5; rightPadding: 5; topPadding: 5; bottomPadding: 5
    leftInset: 0; rightInset: 0; topInset: 0; bottomInset: 0
    // 展开前按实际窗口坐标决定方向，避免先盖住输入框再跳到目标位置。
    onAboutToShow: fieldTop = field.mapToItem(null, 0, 0).y
    enter: Transition {}
    exit: Transition {}
    background: Item {
        Rectangle {
            anchors.fill: parent
            anchors.topMargin: 3
            anchors.bottomMargin: -3
            radius: 10
            color: Qt.alpha(panel.palette.shadow, 0.06)
        }
        Rectangle {
            anchors.fill: parent
            radius: 10
            // Fluent 的面板底色可能半透明，下拉列表下方的表单不能透出。
            color: Qt.alpha(panel.palette.base, 1)
            border.color: Qt.alpha(panel.palette.text, 0.15)
        }
    }
    contentItem: ListView {
        id: list
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        highlightMoveDuration: 0
        ScrollBar.vertical: ScrollBar { policy: ScrollBar.AsNeeded }
    }
}
