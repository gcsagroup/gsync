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
    Rectangle {
        Layout.fillHeight: true
        Layout.preferredWidth: 184
        color: Qt.tint(palette.window, Qt.alpha(palette.accent, 0.055))
        ColumnLayout {
            anchors.fill: parent
            anchors.margins: 12
            spacing: 5
            RowLayout {
                Layout.fillWidth: true
                Layout.bottomMargin: 22
                Layout.topMargin: 8
                AppIcon {
                    Layout.preferredWidth: 32
                    Layout.preferredHeight: 32
                }
                Label {
                    text: "PB Sync"
                    font.pixelSize: 18
                    font.bold: true
                    Layout.fillWidth: true
                }
                GlyphButton {
                    glyph: "\uE72E"
                    label: qsTr("锁定")
                    onClicked: vault.lock()
                }
            }
            Repeater {
                model: [qsTr("收藏夹"), qsTr("密码库"), qsTr("连接与备份")]
                Button {
                    id: navButton
                    required property int index
                    required property string modelData
                    objectName: "nav" + index
                    Layout.fillWidth: true
                    enabled: !workspace.editing && !vault.busy
                    highlighted: workspace.page === index
                    flat: workspace.page !== index
                    text: modelData
                    implicitHeight: 40
                    background: Rectangle {
                        radius: 6
                        color: navButton.highlighted ? Qt.alpha(palette.accent, 0.12) : navButton.hovered ? Qt.alpha(palette.text, 0.055) : "transparent"
                        Rectangle {
                            width: 3
                            height: 18
                            radius: 2
                            visible: navButton.highlighted
                            color: palette.accent
                            anchors.verticalCenter: parent.verticalCenter
                        }
                    }
                    contentItem: RowLayout {
                        spacing: 12
                        UiGlyph {
                            Layout.leftMargin: 10
                            color: navButton.enabled && navButton.highlighted ? palette.accent : navButton.enabled ? palette.buttonText : palette.placeholderText
                            text: ["\uE734", "\uE8D7", "\uE895"][navButton.index]
                        }
                        Label {
                            Layout.fillWidth: true
                            text: navButton.text
                            font.weight: navButton.highlighted ? Font.DemiBold : Font.Normal
                        }
                    }
                    onClicked: {
                        vault.clearError();
                        workspace.page = index;
                    }
                }
            }
            Item {
                Layout.fillHeight: true
            }
            Button {
                Layout.fillWidth: true
                text: qsTr("密码生成器")
                flat: true
                onClicked: workspace.generate()
            }
            Button {
                Layout.fillWidth: true
                visible: !/^https?:/i.test(vault.location)
                flat: true
                objectName: "helloSettings"
                text: vault.hello ? qsTr("关闭 Windows Hello") : "Windows Hello"
                onClicked: {
                    if (vault.hello)
                        vault.windowsHello("");
                    else
                        helloPrompt.open();
                }
            }
        }
    }
    Rectangle {
        Layout.fillHeight: true
        implicitWidth: 1
        color: Qt.alpha(palette.windowText, 0.1)
    }
    Loader {
        id: panel
        Layout.fillWidth: true
        Layout.fillHeight: true
        sourceComponent: workspace.page === 2 ? sync : workspace.page === 0 ? bookmarks : passwords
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
    ConfirmDialog {
        id: helloPrompt
        objectName: "helloPrompt"
        parent: Overlay.overlay
        anchors.centerIn: parent
        modal: true
        title: "Windows Hello"
        confirmText: qsTr("启用")
        onAccepted: vault.windowsHello(verify.text)
        onClosed: verify.clear()
        PasswordField {
            id: verify
            objectName: "helloPassword"
            placeholderText: qsTr("请输入保险库主密码")
        }
    }
}
