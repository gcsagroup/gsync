// 只提示当前协议的预设和已保存的网址。自建地址直接手填，键入和选择均不访问网络。
import QtQuick
import QtQuick.Controls

AISuggestField {
    id: input
    objectName: "aiEndpoint"
    Accessible.name: qsTr("API 地址")
    suggestions: menu
    property string defaultAddress: ""
    property string savedAddress: ""
    property bool ollama: false
    readonly property string cloudAddress: ollama ? "https://ollama.com/api" : ""
    readonly property bool usingCloud: ollama && /^https:\/\/ollama\.com(?::443)?([/?]|$)/i.test(text.trim())
    placeholderText: ollama ? defaultAddress : "https://example.com/v1"
    // 仅在实际提交的地址变化时撤销旧表单的关联。加载已保存配置不属于用户切换。
    property string previousAddress: ""
    signal endpointEdited()
    onTextChanged: {
        const next = text.trim()
        if (next === previousAddress) return
        previousAddress = next
        endpointEdited()
    }

    function load(profile) {
        menu.close()
        filterText = ""
        ollama = profile.provider === "ollama"
        defaultAddress = profile.defaultEndpoint || ""
        savedAddress = profile.endpoint || ""
        previousAddress = savedAddress.trim()
        text = savedAddress
    }
    function selectAddress(option) {
        menu.close()
        text = option.address
        forceActiveFocus()
        selectAll()
    }
    // 本机和远程可用于搜索和读屏，列表只显示网址。查询参数不参与提示，选中时仍回填完整地址。
    readonly property var candidates: {
        const entries = []
        function add(id, address, label) {
            if (!address || entries.some(row => row.address === address)) return
            const url = address.split("?")[0]
            if (!filterText || label.includes(filterText) || url.toLowerCase().includes(filterText))
                entries.push({id, address, url, label})
        }
        add("default", defaultAddress, ollama ? qsTr("本机") : "")
        add("remote", cloudAddress, qsTr("远程"))
        add("saved", savedAddress, "")
        return entries
    }
    onRequested: if (candidates.length) menu.open()
    onConfirmed: index => { if (candidates[index]) selectAddress(candidates[index]) }
    onCandidatesChanged: if (!candidates.length && menu.visible) menu.close()

    ChoicePopup {
        id: menu
        field: input
        objectName: "aiAddressChoices"
        focus: false
        closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutsideParent
        options.model: input.candidates
        onOpened: options.currentIndex = Math.max(0, input.candidates.findIndex(row => row.address === input.text))
        options.delegate: ChoiceItem {
            required property var modelData
            objectName: "aiAddress-" + modelData.id
            text: modelData.url
            Accessible.name: modelData.label ? modelData.label + " " + text : text
            selected: modelData.address === input.text.trim()
            highlighted: ListView.isCurrentItem
            onClicked: input.selectAddress(modelData)
        }
    }
}
