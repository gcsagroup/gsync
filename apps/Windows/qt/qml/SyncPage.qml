// 连接、加密备份与恢复操作均针对当前保险库，目标库密码与服务器口令分别采集。
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

BoundedScrollView {
    id: sync
    required property var host
    contentWidth: availableWidth
    clip: true
    readonly property bool remote: /^https?:/i.test(vault.location)
    readonly property var channel: vault.webDavSync
    readonly property bool compact: availableHeight < 580
    readonly property color ink: palette.window.hslLightness < 0.5 ? "#86dac7" : palette.accent
    readonly property int gutter: availableWidth < 760 ? 14 : 20

    component SectionTitle: Label {
        font.pixelSize: 17
        font.weight: Font.DemiBold
    }
    component SectionPanel: Rectangle {
        Layout.fillWidth: true
        Layout.preferredHeight: sync.compact ? 256 : 320
        radius: 12
        color: Qt.tint(palette.base, Qt.alpha(palette.text, 0.033))
    }
    // 各行都是单一点击目标。说明写明是否切换库、目标位置和密钥用途。
    component VaultCommand: ActionButton {
        id: command
        required property string operation
        required property string glyph
        required property string detail
        flat: true
        Layout.fillWidth: true
        Layout.fillHeight: true
        Layout.preferredHeight: 1
        horizontalPadding: sync.gutter - 6
        enabled: !vault.busy
        Accessible.description: detail
        HoverHandler { cursorShape: Qt.PointingHandCursor }
        contentItem: RowLayout {
            spacing: 12
            UiGlyph {
                Layout.preferredWidth: 28
                text: command.glyph
                font.pixelSize: UiGlyph.Feature
                color: sync.ink
            }
            ColumnLayout {
                Layout.fillWidth: true
                spacing: 3
                Label {
                    text: command.text
                    font.pixelSize: 15
                    font.weight: Font.DemiBold
                }
                Label {
                    text: command.detail
                    Layout.fillWidth: true
                    font.pixelSize: 13
                    color: Qt.alpha(palette.text, 0.66)
                    elide: Text.ElideRight
                }
            }
            UiGlyph {
                text: "\uE76C"
                font.pixelSize: UiGlyph.Indicator
                color: command.hovered ? sync.ink : Qt.alpha(palette.text, 0.52)
            }
        }
        onClicked: vaultDialog.begin(operation, text)
    }

    ColumnLayout {
        width: sync.availableWidth
        spacing: 0
        ColumnLayout {
            Layout.fillWidth: true
            Layout.margins: 20
            spacing: 12
            RowLayout {
                Layout.fillWidth: true
                Layout.minimumHeight: 48
                Label {
                    objectName: "syncHeading"
                    Layout.fillWidth: true
                    text: qsTr("连接与备份")
                    font.pixelSize: 24
                    font.bold: true
                }
                DialogAction {
                    objectName: "configureAI"
                    compact: false
                    text: qsTr("AI 模型与 API")
                    actionIcon: 0xE713
                    enabled: !vault.busy
                    onClicked: aiSettings.begin(false)
                }
            }

            // 路径保留独立选区，点击路径不会跳转或触发远端连接。
            Rectangle {
                Layout.fillWidth: true
                implicitHeight: sync.compact ? 76 : 96
                radius: 12
                color: Qt.tint(palette.base, Qt.alpha(sync.ink, 0.075))
                RowLayout {
                    anchors.fill: parent
                    anchors.leftMargin: sync.gutter
                    anchors.rightMargin: sync.gutter
                    spacing: 14
                    Image {
                        Layout.preferredWidth: 40
                        Layout.preferredHeight: 40
                        source: sync.remote ? "qrc:/icons/vault-cloud.svg" : "qrc:/icons/vault-open.svg"
                        sourceSize: Qt.size(40 * Screen.devicePixelRatio, 40 * Screen.devicePixelRatio)
                        Accessible.ignored: true
                    }
                    ColumnLayout {
                        Layout.fillWidth: true
                        Layout.minimumWidth: 0
                        spacing: 4
                        Label {
                            objectName: "syncVaultName"
                            Layout.fillWidth: true
                            Layout.minimumWidth: 0
                            text: sync.remote ? qsTr("WebDAV 保险库") : systemUi.fileName(vault.location)
                            textFormat: Text.PlainText
                            font.pixelSize: 17
                            font.weight: Font.DemiBold
                            elide: Text.ElideRight
                        }
                        PathField {
                            objectName: "syncLocation"
                            Layout.fillWidth: true
                            Layout.minimumWidth: 0
                            location: vault.location
                            plain: true
                            Accessible.name: qsTr("当前保险库")
                        }
                    }
                    DialogAction {
                        objectName: "connectWebDav"
                        visible: !sync.channel.linked
                        compact: false
                        highlighted: true
                        text: sync.remote ? qsTr("切换 WebDAV") : qsTr("开启 WebDAV 同步")
                        actionIcon: sync.remote ? ActionButton.LinkIcon : 0xE895
                        enabled: !vault.busy
                        onClicked: sync.remote ? sync.host.connectPage() : localConnect.open()
                    }
                }
            }
            // 已绑定时同时展示本地路径和同步目标，用户可以随时手动重试或仅解除本机连接。
            RowLayout {
                visible: sync.channel.linked
                Layout.fillWidth: true
                Layout.leftMargin: sync.gutter
                spacing: 12
                UiGlyph {
                    text: "\uE895"
                    color: sync.ink
                    font.pixelSize: UiGlyph.Feature
                    Layout.preferredWidth: 40
                }
                ColumnLayout {
                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                    spacing: 3
                    Label {
                        objectName: "localSyncStatus"
                        text: sync.channel.busy ? qsTr("正在同步…") : sync.channel.error ? qsTr("同步需要处理") : qsTr("已开启双向同步")
                        font.weight: Font.DemiBold
                    }
                    PathField {
                        Layout.fillWidth: true
                        Layout.minimumWidth: 0
                        location: sync.channel.address
                        plain: true
                        Accessible.name: qsTr("WebDAV 同步目录")
                    }
                }
                DialogAction {
                    objectName: "synchronizeNow"
                    text: qsTr("立即同步")
                    actionIcon: ActionButton.RetryIcon
                    enabled: !sync.channel.busy && !!sync.channel.address
                    onClicked: sync.channel.synchronize()
                }
                DialogAction {
                    objectName: "disconnectWebDav"
                    text: qsTr("断开")
                    actionIcon: 0xE785
                    enabled: !sync.channel.busy
                    onClicked: unlinkDialog.open()
                }
            }
            Label {
                Layout.fillWidth: true
                visible: !!text && !localConnect.visible
                text: sync.channel.error
                textFormat: Text.PlainText
                wrapMode: Text.Wrap
                color: palette.window.hslLightness < 0.5 ? "#ff9e91" : "#b23d31"
            }

            GridLayout {
                Layout.fillWidth: true
                Layout.topMargin: sync.compact ? 4 : 12
                columns: 2
                uniformCellWidths: true
                columnSpacing: sync.gutter
                rowSpacing: 12
                SectionTitle { text: qsTr("浏览器收藏夹") }
                SectionTitle { text: qsTr("备份与恢复") }
                SectionPanel {
                    BrowserConnections {
                        anchors.fill: parent
                        anchors.margins: 6
                        anchors.leftMargin: sync.gutter
                        anchors.rightMargin: sync.gutter
                    }
                }
                SectionPanel {
                    ColumnLayout {
                        anchors.fill: parent
                        anchors.margins: 6
                        spacing: 0
                        VaultCommand {
                            objectName: "backupVault"
                            operation: "backup"
                            glyph: "\uE896"
                            text: qsTr("完整备份")
                            detail: qsTr("保存当前保险库的加密副本")
                        }
                        VaultCommand {
                            objectName: "restoreFileVault"
                            operation: "restoreFile"
                            glyph: "\uE8E5"
                            text: qsTr("恢复到新文件")
                            detail: qsTr("恢复并打开新的本地保险库")
                        }
                        VaultCommand {
                            objectName: "recoveryVault"
                            operation: "recovery"
                            glyph: "\uE8D7"
                            text: qsTr("保存恢复密钥")
                            detail: qsTr("忘记主密码时可用密钥解锁")
                        }
                    }
                }
            }
            Label {
                text: vault.error
                visible: !!text
                textFormat: Text.PlainText
                wrapMode: Text.Wrap
                Layout.fillWidth: true
                color: "#b23d31"
            }
        }
    }
    AISettingsDialog { id: aiSettings }
    LocalWebDavDialog { id: localConnect }
    ConfirmDialog {
        id: unlinkDialog
        title: qsTr("断开 WebDAV 同步？")
        subject: sync.channel.address
        explanation: qsTr("停止此设备的双向同步并移除连接授权。本地和远端数据都会保留。")
        confirmName: "confirmUnlink"
        confirmText: qsTr("断开同步")
        confirmIcon: 0xE785
        onAccepted: sync.channel.unlink()
    }
    FluentDialog {
        id: vaultDialog
        objectName: "vaultOperation"
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: 460
        modal: true
        property string operation
        function begin(op, titleText) {
            operation = op;
            title = titleText;
            warning.text = "";
            open();
        }
        onClosed: {
            secret.clear();
            again.clear();
        }
        contentItem: ColumnLayout {
            PasswordField {
                id: secret
                objectName: "vaultOperationSecret"
                Layout.fillWidth: true
                placeholderText: vaultDialog.operation === "recovery" ? qsTr("请输入当前保险库主密码") : qsTr("请设置目标保险库主密码")
            }
            PasswordField {
                id: again
                visible: vaultDialog.operation !== "recovery"
                Layout.fillWidth: true
                placeholderText: qsTr("请再次输入主密码")
            }
            Label {
                id: warning
                visible: !!text
                color: "#b23d31"
            }
            DialogAction {
                Layout.alignment: Qt.AlignRight
                objectName: "confirmVaultOperation"
                actionIcon: vaultDialog.operation === "backup" ? ActionButton.SaveIcon
                          : vaultDialog.operation === "recovery" ? ActionButton.KeyIcon : ActionButton.RestoreIcon
                text: vaultDialog.operation === "backup" ? qsTr("备份")
                    : vaultDialog.operation === "recovery" ? qsTr("查看密钥") : qsTr("恢复")
                highlighted: true
                onClicked: {
                    if (!secret.text || (again.visible && secret.text !== again.text)) {
                        warning.text = qsTr("请检查主密码");
                        return;
                    }
                    if (vaultDialog.operation === "recovery")
                        vault.recovery(secret.text);
                    else {
                        const file = systemUi.chooseVault(true, vaultDialog.title, vault.vaultPickerDirectory(""));
                        if (!file)
                            return;
                        vault.backup(file, secret.text, vaultDialog.operation === "restoreFile");
                    }
                    vaultDialog.close();
                }
            }
        }
    }
}
