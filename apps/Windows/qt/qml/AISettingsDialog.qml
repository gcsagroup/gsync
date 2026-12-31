// 模型设置按协议回读本机配置。只在请求模型提示时访问当前地址，关闭时释放表单中的密钥。
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import "AIModelNames.js" as ModelNames

FluentDialog {
    id: dialog
    objectName: "aiSettingsDialog"
    parent: Overlay.overlay
    anchors.centerIn: parent
    modal: true
    dim: false
    closePolicy: Popup.CloseOnEscape
    width: Math.min(512, parent.width - 32)
    height: Math.min(form.implicitHeight + header.height + topPadding + bottomPadding
                     + saveButton.implicitHeight + layout.spacing, parent.height - 32)
    title: qsTr("模型设置")
    property string providerId: ""
    signal saved()

    // 不给整个工作区加灰色遮罩。只在弹窗周围投下轻微阴影，软件渲染下也能看清白色面板边缘。
    Item {
        parent: dialog.background.parent
        width: dialog.width
        height: dialog.height
        z: dialog.background.z - 1
        Repeater {
            model: 10
            Rectangle {
                required property int index
                anchors.fill: parent
                anchors.margins: -index - 1
                anchors.topMargin: anchors.margins + 3
                anchors.bottomMargin: anchors.margins - 3
                radius: 10 + index
                color: Qt.alpha(dialog.palette.shadow, (10 - index) * 0.002)
            }
        }
    }

    function loadProfile(id) {
        choices.close()
        const profile = vault.aiProfile(id)
        providerId = profile.provider || "openai"
        provider.currentIndex = provider.model.findIndex(name => name.toLowerCase() === providerId)
        endpoint.load(profile)
        token.revealed = false
        token.text = profile.key || ""
        model.showModel(profile.model || "")
    }
    function begin() {
        vault.clearError()
        loadProfile("")
        open()
    }
    function values() {
        return {provider: providerId, endpoint: endpoint.text.trim(),
                model: model.modelId, key: token.text}
    }
    onAboutToHide: {
        choices.close()
        endpoint.suggestions.close()
        provider.popup.close()
    }
    onClosed: {
        token.clear()
        token.revealed = false
        endpoint.load({})
        model.clear()
    }
    Connections {
        target: vault
        function onLocked() { dialog.close() }
    }

    component FieldLabel: Label {
        Layout.topMargin: 8
        font.weight: Font.DemiBold
    }
    contentItem: ColumnLayout {
        id: layout
        spacing: 18
        BoundedScrollView {
            id: scroll
            Layout.fillWidth: true
            Layout.fillHeight: true
            contentWidth: availableWidth
            clip: true
            ColumnLayout {
                id: form
                width: scroll.availableWidth - (implicitHeight > scroll.availableHeight ? 12 : 0)
                spacing: 7
                FieldLabel { text: qsTr("服务协议"); Layout.topMargin: 0 }
                BoundedComboBox {
                    id: provider
                    objectName: "aiProvider"
                    Layout.fillWidth: true
                    enabled: !vault.busy
                    Accessible.name: qsTr("服务协议")
                    model: ["OpenAI", "Claude", "Gemini", "Grok", "Ollama"]
                    onActivated: {
                        const next = currentText.toLowerCase()
                        if (next === dialog.providerId) return
                        vault.clearError()
                        dialog.loadProfile(next)
                    }
                }
                FieldLabel { text: qsTr("API 地址") }
                AIEndpointField {
                    id: endpoint
                    Layout.fillWidth: true
                    enabled: !vault.busy
                    // 手输、粘贴和选择预设走同一清理路径，未保存的密钥也不能随地址带到另一服务。
                    // 后端在拉取模型和保存配置时仍独立核对来源。
                    onEndpointEdited: {
                        choices.close()
                        token.clear()
                        token.revealed = false
                        model.clear()
                    }
                }
                FieldLabel { text: qsTr("API 密钥") }
                PasswordField {
                    id: token
                    objectName: "aiKey"
                    Layout.fillWidth: true
                    enabled: !vault.busy
                    onTextChanged: choices.close()
                    Accessible.name: qsTr("API 密钥")
                    placeholderText: endpoint.usingCloud ? qsTr("请输入 Ollama API 密钥")
                                   : endpoint.ollama ? qsTr("可选") : qsTr("请输入密钥，自建服务可留空")
                }
                FieldLabel { text: qsTr("模型") }
                AISuggestField {
                    id: model
                    objectName: "aiModel"
                    Layout.fillWidth: true
                    enabled: !vault.busy
                    Accessible.name: qsTr("模型")
                    placeholderText: qsTr("选择或输入模型名称")
                    // 选中时记住原始 ID，编辑时还原原文。手填值原样使用，不能从显示名反推 ID。
                    property string selectedId: ""
                    readonly property string modelId: selectedId || text.trim()
                    function showModel(id) {
                        text = ModelNames.display(id)
                        selectedId = id
                    }
                    onTextChanged: selectedId = ""
                    onActiveFocusChanged: {
                        if (!activeFocus) showModel(modelId)
                        else if (selectedId) text = selectedId
                    }
                    suggestions: choices
                    onRequested: {
                        if (selectedId) text = selectedId
                        if (endpoint.text.trim()) choices.load(dialog.values())
                    }
                    onConfirmed: index => choices.choose(choices.matches[index])
                    AIModelPopup {
                        id: choices
                        objectName: "aiModelChoices"
                        field: model
                        inSettings: true
                        fieldFilter: model.filterText
                        currentModel: model.modelId
                        onPicked: name => {
                            model.forceActiveFocus()
                            model.showModel(name)
                            model.selectAll()
                        }
                    }
                }
                Label {
                    visible: !!text
                    Layout.fillWidth: true
                    textFormat: Text.PlainText
                    wrapMode: Text.Wrap
                    color: palette.window.hslLightness < 0.5 ? "#ffa297" : "#b23d31"
                    text: vault.error
                }
            }
        }
        DialogAction {
            id: saveButton
            objectName: "aiSaveProfile"
            Layout.alignment: Qt.AlignRight
            text: qsTr("保存设置")
            actionIcon: ActionButton.ConfirmIcon
            highlighted: true
            enabled: !vault.busy && !!endpoint.text.trim() && !!model.modelId
            onClicked: if (vault.saveAIProfile(dialog.values())) { dialog.close(); dialog.saved() }
        }
    }
}
