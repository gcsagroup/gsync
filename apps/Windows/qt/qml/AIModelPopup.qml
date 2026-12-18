// 设置和输入栏共用模型菜单。仅打开时请求名称，筛选在本地完成，密钥不进入菜单缓存。
import QtQuick
import QtQuick.Controls
import "AIModelNames.js" as ModelNames

ChoicePopup {
    id: popup
    required property string currentModel
    property bool inSettings: false
    property string fieldFilter: ""
    property string loadError: ""
    property var names: []
    property bool loading: false
    readonly property string query: ModelNames.searchKey(inSettings ? fieldFilter : search.text)
    readonly property var matches: !query ? names : names.filter(name => ModelNames.searchKey(name).includes(query))
    readonly property bool selectable: !loading && matches.length > 0
    signal picked(string name)
    focus: !inSettings
    topPadding: inSettings ? 5 : 49
    desiredRows: Math.min(maxRows, Math.max(1, inSettings ? matches.length : names.length))
    // 输入框保留键盘焦点，短列表和长列表始终朝同一侧展开，筛选时避免来回跳动。
    above: inSettings ? spaceAbove > spaceBelow : true
    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutsideParent

    // 先显示下拉框，用户可在服务响应前输入关键词，也可关闭菜单撤销请求。
    function load(profile) {
        if (vault.busy || !profile.provider) return
        names = []
        loadError = ""
        loading = true
        open()
        vault.fetchAIModels(profile)
    }
    Connections {
        target: vault
        function onAiModelsLoaded(models, error) {
            if (!popup.loading) return
            // 自建服务可能不列出手填的模型，输入栏应允许切回原选项。
            const appendCurrent = !error && !popup.inSettings && popup.currentModel && !models.includes(popup.currentModel)
            popup.loadError = error
            popup.names = appendCurrent ? [popup.currentModel, ...models] : models
            popup.loading = false
        }
    }
    onAboutToHide: {
        if (loading) vault.cancelAIModels()
        loading = false
        search.clear()
    }
    onClosed: if (inSettings) names = []
    function choose(name) {
        if (!selectable || !name) return
        close()
        picked(name)
    }
    function highlightCurrent() {
        if (!opened) return
        options.currentIndex = selectable ? Math.max(0, matches.indexOf(currentModel)) : -1
        if (selectable) options.positionViewAtIndex(options.currentIndex, ListView.Contain)
    }
    onOpened: {
        if (!inSettings) search.forceActiveFocus()
        highlightCurrent()
    }
    onMatchesChanged: if (opened) Qt.callLater(highlightCurrent)
    // 搜索框固定在 ListView 上方，滚动长列表时仍能继续键入。方向键只改变高亮。
    FormField {
        id: search
        objectName: "aiModelSearch"
        visible: !popup.inSettings
        parent: popup.options.parent
        x: 8
        y: 7
        width: popup.width - 16
        height: UiSize.Compact
        leftPadding: 35
        rightPadding: 36
        placeholderText: qsTr("筛选模型")
        Accessible.name: placeholderText
        UiGlyph {
            x: 11
            anchors.verticalCenter: parent.verticalCenter
            text: "\uE721"
            font.pixelSize: 14
            color: Qt.alpha(palette.text, 0.6)
        }
        GlyphButton {
            anchors.right: parent.right
            anchors.verticalCenter: parent.verticalCenter
            visible: search.length > 0
            glyph: "\uE711"
            glyphSize: UiGlyph.Indicator
            label: qsTr("清空筛选")
            onClicked: { search.clear(); search.forceActiveFocus() }
        }
        Keys.onPressed: event => {
            if (inputMethodComposing) return
            const list = popup.options
            if (event.key === Qt.Key_Return || event.key === Qt.Key_Enter) {
                event.accepted = true
                popup.choose(popup.matches[list.currentIndex])
            } else if (event.key === Qt.Key_Up || event.key === Qt.Key_Down) {
                event.accepted = true
                if (popup.selectable) {
                    const step = event.key === Qt.Key_Up ? -1 : 1
                    list.currentIndex = Math.max(0, Math.min(list.count - 1, list.currentIndex + step))
                }
            }
        }
    }
    options.model: selectable ? matches : [loading ? qsTr("正在获取模型…") : loadError || qsTr("没有匹配的模型")]
    options.delegate: ChoiceItem {
        required property string modelData
        objectName: "aiModelChoice-" + modelData
        text: popup.selectable ? ModelNames.display(modelData) : modelData
        enabled: popup.selectable
        selected: enabled && modelData === popup.currentModel
        highlighted: enabled && ListView.isCurrentItem
        onClicked: popup.choose(modelData)
    }
}
