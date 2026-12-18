// 输入栏内按需获取当前服务的模型。本次解锁只缓存名称，保存服务配置后重新获取。
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Button {
    id: control
    objectName: "aiModelSwitch"
    required property string modelName
    signal configure()
    signal selected(string name)
    property var names: []
    property bool listing: false
    readonly property color ink: Qt.alpha(palette.text, enabled ? 0.76 : 0.44)

    function reset() { names = [] }
    onClicked: {
        if (menu.visible) {
            menu.close()
        } else if (!modelName) {
            configure()
        } else if (names.length) {
            menu.open()
        } else {
            const profile = vault.aiProfile("")
            if (!profile.provider) return
            listing = true
            menu.open()
            vault.fetchAIModels(profile)
        }
    }
    Connections {
        target: vault
        function onAiModelsLoaded(models) {
            if (!control.listing) return
            // 自建服务可能不列出手填的模型，仍应允许切回原选项。
            control.names = models.includes(control.modelName) ? models : [control.modelName, ...models]
            control.listing = false
        }
        function onChanged() {
            // 请求失败时不会收到模型列表，关闭等待行，保留会话返回的错误和原模型。
            if (control.listing && !vault.busy) menu.close()
        }
    }

    enabled: !vault.busy || listing
    text: modelName || qsTr("选择模型")
    Accessible.name: modelName ? qsTr("切换模型，当前为 %1").arg(modelName) : text
    ToolTip.visible: hovered && title.truncated && !menu.visible && !text.includes("<")
    ToolTip.text: text
    implicitHeight: UiSize.Compact
    implicitWidth: contentItem.implicitWidth + leftPadding + rightPadding
    leftPadding: 10; rightPadding: 10; topPadding: 0; bottomPadding: 0
    leftInset: 0; rightInset: 0; topInset: 0; bottomInset: 0
    contentItem: RowLayout {
        spacing: 8
        Label {
            id: title
            Layout.fillWidth: true
            text: control.text
            textFormat: Text.PlainText
            font.pixelSize: 14
            font.weight: Font.Medium
            elide: Text.ElideMiddle
            color: control.ink
        }
        UiGlyph {
            text: menu.visible ? "\uE70E" : "\uE70D"
            font.pixelSize: UiGlyph.Indicator
            color: control.ink
        }
    }
    background: Rectangle {
        radius: 9
        color: Qt.alpha(palette.text, control.down || menu.visible ? 0.09 : control.hovered ? 0.055 : 0)
    }
    AIModelPopup {
        id: menu
        objectName: "aiSwitchChoices"
        field: control
        // 从整个输入框上沿向上展开，切换时问题草稿仍可见。
        x: -control.x
        y: -control.y - height - gap
        width: Math.max(260, control.width)
        names: control.names
        currentModel: control.modelName
        loading: control.listing
        onPicked: name => control.selected(name)
        onAboutToHide: {
            // 设置对话框也使用同一异步入口，只取消由本菜单发起且尚未完成的请求。
            if (control.listing && vault.busy) vault.cancelAI()
            control.listing = false
        }
    }
}
