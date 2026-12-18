// 设置表单与对话输入框共用模型菜单。键盘移动只改变高亮，点击或回车才提交模型名。
import QtQuick
import QtQuick.Controls

ChoicePopup {
    id: popup
    required property var names
    required property string currentModel
    property bool loading: false
    signal picked(string name)
    focus: true
    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutsideParent

    function choose(name) {
        if (loading || !name) return
        close()
        picked(name)
    }
    function highlightCurrent() {
        if (!opened) return
        options.currentIndex = loading ? -1 : Math.max(0, names.indexOf(currentModel))
        options.forceActiveFocus()
    }
    onOpened: highlightCurrent()
    onLoadingChanged: if (opened && !loading) Qt.callLater(highlightCurrent)
    options.model: loading ? [qsTr("正在获取模型…")] : names
    options.keyNavigationEnabled: true
    options.Keys.onReturnPressed: choose(names[options.currentIndex])
    options.Keys.onEnterPressed: choose(names[options.currentIndex])
    options.delegate: ChoiceItem {
        required property string modelData
        objectName: "aiModelChoice-" + modelData
        text: modelData
        enabled: !popup.loading
        selected: enabled && modelData === popup.currentModel
        highlighted: enabled && ListView.isCurrentItem
        // 系统提示会自动解析富文本，服务返回的带标签名称只在纯文本列表中显示。
        ToolTip.visible: hovered && contentItem.implicitWidth > availableWidth && !text.includes("<")
        ToolTip.text: text
        onClicked: popup.choose(modelData)
    }
}
