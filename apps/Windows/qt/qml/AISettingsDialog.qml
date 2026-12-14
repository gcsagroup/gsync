// 两个入口共用模型配置表单；切换协议时回读该服务的本机密钥，关闭时清理编辑内容。
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

FluentDialog {
    id: dialog
    objectName: "aiSettingsDialog"
    parent: Overlay.overlay
    anchors.centerIn: parent
    modal: true
    width: Math.min(536, parent.width - 32)
    height: Math.min(form.implicitHeight + 164, parent.height - 32)
    title: qsTr("AI 模型与 API")
    property bool reading: false
    property bool listing: false
    property var models: []
    readonly property var providers: ["openai", "claude", "gemini", "grok"]
    signal saved()
    function loadProfile(id) {
        const profile = vault.aiProfile(id)
        provider.currentIndex = Math.max(0, providers.indexOf(profile.provider))
        endpoint.text = profile.endpoint || ""
        token.revealed = false
        token.text = profile.key || ""
        models = []
        model.text = profile.model || ""
        feedback.text = ""
    }
    function begin(forReading) {
        reading = forReading
        vault.clearError()
        loadProfile("")
        open()
    }
    function values() {
        return {provider: providers[provider.currentIndex], endpoint: endpoint.text.trim(),
                model: model.text.trim(), key: token.text}
    }
    onAboutToHide: if (listing) vault.cancelAI()
    onClosed: {
        listing = false
        token.clear()
        token.revealed = false
        endpoint.clear()
        models = []
        model.clear()
    }
    Connections {
        target: vault
        function onLocked() { dialog.close() }
        function onChanged() { if (!vault.busy) dialog.listing = false }
        function onAiModelsLoaded(names) {
            if (!dialog.visible || !dialog.listing) return
            dialog.models = names
            feedback.text = names.length ? "" : qsTr("服务没有返回可用模型，可手动输入")
            if (names.length) choices.open()
        }
    }
    component FieldLabel: Label {
        Layout.topMargin: 5
        font.weight: Font.DemiBold
    }
    contentItem: ColumnLayout {
        spacing: 12
        BoundedScrollView {
            id: scroll
            Layout.fillWidth: true
            Layout.fillHeight: true
            contentWidth: availableWidth
            clip: true
            ColumnLayout {
                id: form
                width: scroll.availableWidth - 8
                spacing: 7
                FieldLabel { text: qsTr("服务协议"); Layout.topMargin: 0 }
                TabBar {
                    id: provider
                    objectName: "aiProvider"
                    Layout.fillWidth: true
                    enabled: !vault.busy
                    padding: 4
                    spacing: 3
                    background: Rectangle { radius: 8; color: Qt.alpha(palette.text, 0.05) }
                    Repeater {
                        model: ["OpenAI", "Claude", "Gemini", "Grok"]
                        TabButton {
                            id: option
                            required property int index
                            required property string modelData
                            text: modelData
                            implicitHeight: 34
                            onClicked: {
                                vault.clearError()
                                dialog.loadProfile(dialog.providers[index])
                            }
                            contentItem: Label {
                                text: option.text
                                horizontalAlignment: Text.AlignHCenter
                                verticalAlignment: Text.AlignVCenter
                                font.weight: option.checked ? Font.DemiBold : Font.Normal
                                color: option.checked ? palette.accent : palette.text
                            }
                            background: Rectangle {
                                radius: 5
                                color: option.checked ? palette.base : Qt.alpha(palette.text, option.hovered ? 0.05 : 0)
                                border.color: Qt.alpha(palette.text, option.checked ? 0.14 : 0)
                            }
                        }
                    }
                }
                FieldLabel { text: qsTr("API 地址") }
                FormField {
                    id: endpoint
                    objectName: "aiEndpoint"
                    Layout.fillWidth: true
                    enabled: !vault.busy
                    placeholderText: "https://example.com/v1"
                }
                FieldLabel { text: qsTr("API 密钥") }
                PasswordField {
                    id: token
                    objectName: "aiKey"
                    Layout.fillWidth: true
                    enabled: !vault.busy
                    placeholderText: qsTr("请输入密钥，自建服务可留空")
                }
                FieldLabel { text: qsTr("模型") }
                RowLayout {
                    Layout.fillWidth: true
                    spacing: 8
                    FormField {
                        id: model
                        objectName: "aiModel"
                        Layout.fillWidth: true
                        enabled: !vault.busy
                        placeholderText: qsTr("输入模型名称或从列表选择")
                        rightPadding: dialog.models.length ? 36 : 12
                        GlyphButton {
                            anchors.right: parent.right
                            anchors.verticalCenter: parent.verticalCenter
                            visible: dialog.models.length > 0
                            glyph: "\uE70D"
                            glyphSize: UiGlyph.Indicator
                            label: qsTr("选择模型")
                            onClicked: choices.open()
                        }
                        Popup {
                            id: choices
                            objectName: "aiModelChoices"
                            y: model.height + 2
                            width: model.width
                            // Fluent Popup 分别设置了四边内距，按真实行高留足点击区域。
                            height: Math.min(5, dialog.models.length) * 34 + topPadding + bottomPadding
                            leftPadding: 4
                            rightPadding: 4
                            topPadding: 4
                            bottomPadding: 4
                            margins: 8
                            focus: true
                            onOpened: {
                                modelList.currentIndex = Math.max(0, dialog.models.indexOf(model.text))
                                modelList.forceActiveFocus()
                            }
                            function choose(name) { model.text = name; close(); model.forceActiveFocus() }
                            contentItem: ListView {
                                boundsBehavior: Flickable.StopAtBounds
                                id: modelList
                                clip: true
                                model: dialog.models
                                keyNavigationEnabled: true
                                Keys.onReturnPressed: if (currentIndex >= 0) choices.choose(dialog.models[currentIndex])
                                ScrollBar.vertical: ScrollBar {}
                                delegate: ItemDelegate {
                                    required property string modelData
                                    objectName: "aiModelChoice-" + modelData
                                    width: modelList.width
                                    height: 34
                                    text: modelData
                                    highlighted: ListView.isCurrentItem
                                    onClicked: choices.choose(modelData)
                                }
                            }
                        }
                    }
                    DialogAction {
                        objectName: "aiFetchModels"
                        compact: false
                        text: dialog.listing ? qsTr("获取中") : qsTr("获取模型")
                        actionIcon: ActionButton.RetryIcon
                        enabled: !vault.busy && !!endpoint.text.trim()
                        onClicked: {
                            feedback.text = ""
                            dialog.listing = true
                            vault.fetchAIModels(dialog.values())
                        }
                    }
                }
                Label {
                    id: feedback
                    visible: !!text
                    Layout.fillWidth: true
                    wrapMode: Text.Wrap
                }
                Label {
                    visible: !!text
                    Layout.fillWidth: true
                    textFormat: Text.PlainText
                    wrapMode: Text.Wrap
                    color: "#b23d31"
                    text: vault.error
                }
            }
        }
        Rectangle { Layout.fillWidth: true; implicitHeight: 1; color: Qt.alpha(palette.text, 0.11) }
        RowLayout {
            Layout.fillWidth: true
            spacing: 10
            UiGlyph {
                text: "\uE72E"
                color: Qt.alpha(palette.text, 0.7)
            }
            Label {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                font.pixelSize: 12
                lineHeight: 1.12
                color: Qt.alpha(palette.text, 0.72)
                text: qsTr("密钥仅存于本机。读取时，所选网页正文和候选目录名称会发送到此服务。")
            }
            DialogAction {
                objectName: "aiSaveProfile"
                text: dialog.reading ? qsTr("读取全文") : qsTr("保存设置")
                actionIcon: dialog.reading ? ActionButton.StartIcon : ActionButton.ConfirmIcon
                highlighted: true
                enabled: !vault.busy && !!endpoint.text.trim() && !!model.text.trim()
                onClicked: if (vault.saveAIProfile(dialog.values())) { dialog.close(); dialog.saved() }
            }
        }
    }
}
