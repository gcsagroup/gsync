// 下拉列表由 Fluent 样式按需创建，展开时也采用与主列表一致的滚动边界。
import QtQuick
import QtQuick.Controls

ComboBox {
    id: box
    implicitHeight: UiSize.Form
    topInset: 0
    bottomInset: 0
    Binding {
        target: box.popup.visible ? box.popup.contentItem as Flickable : null
        property: "boundsBehavior"
        value: Flickable.StopAtBounds
    }
}
