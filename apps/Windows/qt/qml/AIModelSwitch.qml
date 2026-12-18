// 输入栏内按需获取当前服务的模型。本次解锁只缓存名称，保存服务配置后重新获取。
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import "AIModelNames.js" as ModelNames

Button {
    id: control
    objectName: "aiModelSwitch"
    required property string modelName
    signal configure()
    signal selected(string name)
    readonly property color ink: Qt.alpha(palette.text, enabled ? 0.76 : 0.44)

    function reset() { menu.names = [] }
    onClicked: {
        if (menu.visible) {
            menu.close()
        } else if (!modelName) {
            configure()
        } else if (menu.names.length) {
            menu.open()
        } else {
            menu.load(vault.aiProfile(""))
        }
    }

    enabled: !vault.busy
    text: modelName ? ModelNames.display(modelName) : qsTr("选择模型")
    Accessible.name: modelName ? qsTr("切换模型，当前为 %1").arg(text) : text
    implicitHeight: UiSize.Compact
    implicitWidth: contentItem.implicitWidth + leftPadding + rightPadding
    leftPadding: 10; rightPadding: 10; topPadding: 0; bottomPadding: 0
    leftInset: 0; rightInset: 0; topInset: 0; bottomInset: 0
    contentItem: RowLayout {
        spacing: 8
        Label {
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
        // 贴着模型按钮向上展开，草稿行数不影响菜单与按钮的间距。
        field: control
        width: Math.max(260, control.width)
        currentModel: control.modelName
        onPicked: name => control.selected(name)
    }
}
