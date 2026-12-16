// 侧栏和工具入口在所有已解锁页面保持一致。进入编辑时，切换选择前须先保存或取消草稿。
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

RowLayout {
    id: workspace
    required property var host
    property int page: 0
    property bool editing: panel.item && panel.item.editing === true
    signal generate
    spacing: 0
    // 导航直接放在窗口背景上，工具和主导航的图标、文字各自对齐。
    component SidebarButton: Button {
        id: control
        property string glyph
        property url artwork
        property bool showSwitch: false
        property bool switchedOn: false
        Layout.fillWidth: true
        implicitHeight: UiSize.Form
        leftPadding: 12
        rightPadding: 8
        Accessible.name: text
        flat: true
        background: Rectangle {
            radius: 8
            color: control.down ? Qt.alpha(palette.accent, 0.16)
                 : control.highlighted ? Qt.alpha(palette.accent, 0.11)
                 : control.hovered ? Qt.alpha(palette.text, 0.045) : "transparent"
            Rectangle {
                width: 3
                height: 18
                radius: 2
                visible: control.highlighted
                color: palette.accent
                anchors.verticalCenter: parent.verticalCenter
            }
        }
        contentItem: RowLayout {
            spacing: 8
            UiGlyph {
                visible: !!text
                Layout.preferredWidth: UiGlyph.Feature
                text: control.glyph
                color: control.highlighted && control.enabled ? palette.accent : palette.buttonText
            }
            UiSymbolImage {
                visible: !!control.artwork.toString()
                source: control.artwork
            }
            Label {
                objectName: control.objectName + "Label"
                Layout.fillWidth: true
                text: control.text
                elide: Text.ElideRight
                font.weight: control.highlighted ? Font.DemiBold : Font.Normal
            }
            // 开关仅反映系统确认后的状态，点整行仍由原来的验证流程处理。
            Rectangle {
                visible: control.showSwitch
                implicitWidth: 26
                implicitHeight: 15
                radius: 8
                color: control.switchedOn ? palette.accent : Qt.alpha(palette.text, 0.38)
                Rectangle {
                    x: control.switchedOn ? 13 : 2
                    y: 2
                    width: 11
                    height: 11
                    radius: 6
                    color: "white"
                }
            }
        }
    }
    Item {
        Layout.fillHeight: true
        Layout.preferredWidth: 204
        ColumnLayout {
            anchors.fill: parent
            anchors.margins: 12
            // 首项与页面标题居中对齐，末项与列表底部的回收站对齐。
            anchors.topMargin: 23
            anchors.bottomMargin: 30
            spacing: 5
            Repeater {
                model: [qsTr("收藏夹"), qsTr("密码库"), qsTr("连接与备份")]
                SidebarButton {
                    required property int index
                    required property string modelData
                    objectName: "nav" + index
                    enabled: !workspace.editing && !vault.busy
                    highlighted: workspace.page === index
                    text: modelData
                    glyph: ["\uE734", "\uE8D7", "\uE895"][index]
                    onClicked: {
                        vault.clearError();
                        workspace.page = index;
                    }
                }
            }
            Item {
                Layout.fillHeight: true
            }
            SidebarButton {
                objectName: "workspaceGenerator"
                artwork: "qrc:/icons/dice.svg"
                text: qsTr("密码生成器")
                onClicked: workspace.generate()
            }
            SidebarButton {
                visible: !/^https?:/i.test(vault.location)
                objectName: "helloSettings"
                glyph: "\uE928"
                text: "Windows Hello"
                Accessible.name: vault.hello ? qsTr("关闭 Windows Hello") : qsTr("启用 Windows Hello")
                showSwitch: true
                switchedOn: vault.hello
                font.pixelSize: 13
                onClicked: {
                    if (vault.hello)
                        vault.windowsHello("");
                    else
                        helloPrompt.open();
                }
            }
        }
    }
    // 内容底板常驻，避免分隔线贯穿标题栏，切页时也不会重建窗口边界。
    Rectangle {
        objectName: "workspaceSurface"
        Layout.fillWidth: true
        Layout.fillHeight: true
        Layout.rightMargin: 12
        Layout.bottomMargin: 12
        radius: 14
        color: palette.base
        Loader {
            id: panel
            anchors.fill: parent
            sourceComponent: workspace.page === 2 ? sync : workspace.page === 0 ? bookmarks : passwords
        }
    }
    Component {
        id: bookmarks
        BookmarkPage {}
    }
    Component {
        id: passwords
        PasswordLibrary {}
    }
    Component {
        id: sync
        SyncPage {
            host: workspace.host
        }
    }
    // Windows Hello 只校验主密码，沿用普通表单的单个提交按钮。
    FluentDialog {
        id: helloPrompt
        objectName: "helloPrompt"
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: Math.min(380, parent.width - 32)
        modal: true
        title: "Windows Hello"
        onAccepted: vault.windowsHello(verify.text)
        onClosed: verify.clear()
        contentItem: ColumnLayout {
            spacing: 20
            PasswordField {
                id: verify
                objectName: "helloPassword"
                Layout.fillWidth: true
                placeholderText: qsTr("请输入保险库主密码")
            }
            DialogAction {
                Layout.alignment: Qt.AlignRight
                text: qsTr("启用")
                actionIcon: ActionButton.ConfirmIcon
                highlighted: true
                onClicked: helloPrompt.accept()
            }
        }
    }
}
