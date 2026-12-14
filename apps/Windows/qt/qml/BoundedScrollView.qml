// 表单、文本与弹窗共用边界行为；保留滚轮和触摸惯性，到达内容边缘立即停下。
import QtQuick
import QtQuick.Controls

ScrollView {
    id: view
    Binding {
        target: view.contentItem as Flickable
        property: "boundsBehavior"
        value: Flickable.StopAtBounds
    }
}
