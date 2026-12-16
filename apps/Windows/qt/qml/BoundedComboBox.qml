// 保留 ComboBox 的选值和键盘行为，外观与同一行的表单输入框对齐。
import QtQuick
import QtQuick.Controls

ComboBox {
    id: box
    implicitWidth: 180
    implicitHeight: UiSize.Form
    leftInset: 0; rightInset: 0; topInset: 0; bottomInset: 0
    leftPadding: 13; rightPadding: 40; topPadding: 0; bottomPadding: 0
    indicator: UiGlyph {
        x: box.width - width - 14
        y: (box.height - height) / 2
        font.pixelSize: UiGlyph.Indicator
        text: box.popup.visible ? "\uE70E" : "\uE70D"
        color: box.popup.visible ? box.palette.accent : Qt.alpha(box.palette.text, box.enabled ? 0.72 : 0.4)
    }
    contentItem: Text {
        text: box.displayText
        textFormat: Text.PlainText
        verticalAlignment: Text.AlignVCenter
        elide: Text.ElideMiddle
        font.pixelSize: 14
        color: box.palette.text
    }
    background: Rectangle {
        radius: 7
        color: Qt.tint(box.palette.base, Qt.alpha(box.palette.text, box.enabled ? 0.018 : 0.055))
        border.color: box.popup.visible ? box.palette.accent
                    : Qt.alpha(box.palette.text, box.enabled && box.hovered ? 0.32 : 0.20)
    }
    delegate: ChoiceItem {
        required property int index
        required property var modelData
        objectName: box.objectName + "-option-" + index
        text: box.textRole ? modelData[box.textRole] : modelData
        selected: box.currentIndex === index
        highlighted: box.highlightedIndex === index
    }
    popup: ChoicePopup {
        field: box
        options.model: box.delegateModel
        options.currentIndex: box.highlightedIndex
    }
}
