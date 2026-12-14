// 两个资料库共用列表底部的回收站入口，只切换视图，条目操作留在对应条目上。
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Button {
    id: button
    required property bool inTrash
    required property string returnLabel
    text: inTrash ? returnLabel : qsTr("回收站")
    Accessible.name: inTrash ? returnLabel : qsTr("打开回收站")
    flat: true
    implicitHeight: 38
    horizontalPadding: 10
    // 用左对齐的原生图文布局，与树中的文件夹对齐；返回态仍沿用同一点击区域。
    contentItem: RowLayout {
        spacing: 8
        UiSymbolImage {
            objectName: "recycleViewIcon"
            visible: !button.inTrash
            source: "qrc:/icons/recycle-view.svg"
        }
        UiGlyph {
            visible: button.inTrash
            Layout.preferredWidth: UiGlyph.Feature
            text: "\uE72B"
        }
        Label {
            Layout.fillWidth: true
            text: button.text
            elide: Text.ElideRight
        }
        UiGlyph {
            visible: !button.inTrash
            text: "\uE76C"
            font.pixelSize: UiGlyph.Indicator
        }
    }
}
