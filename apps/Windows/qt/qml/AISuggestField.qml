// 设置内的可编辑候选框。单击或键入后在原输入框继续编辑，不用额外的展开按钮或搜索框。
import QtQuick

FormField {
    id: input
    required property ChoicePopup suggestions
    signal requested()
    signal confirmed(int index)
    property string filterText: ""

    function showOptions() {
        if (suggestions.visible) return
        filterText = ""
        requested()
    }
    onPressed: event => {
        if (event.button === Qt.LeftButton) showOptions()
    }
    onTextEdited: {
        filterText = text.trim().toLowerCase()
        if (!suggestions.visible) requested()
    }
    Keys.onPressed: event => {
        if (inputMethodComposing) return
        if (!suggestions.visible) {
            if (event.key === Qt.Key_Down) {
                showOptions()
                event.accepted = true
            }
            return
        }
        const list = suggestions.options
        if (event.key === Qt.Key_Escape || event.key === Qt.Key_Tab || event.key === Qt.Key_Backtab) {
            suggestions.close()
            event.accepted = event.key === Qt.Key_Escape
        } else if (event.key === Qt.Key_Return || event.key === Qt.Key_Enter) {
            event.accepted = true
            if (list.currentIndex >= 0) confirmed(list.currentIndex)
        } else if (event.key === Qt.Key_Up || event.key === Qt.Key_Down) {
            event.accepted = true
            const step = event.key === Qt.Key_Up ? -1 : 1
            list.currentIndex = Math.max(0, Math.min(list.count - 1, list.currentIndex + step))
        }
    }
}
