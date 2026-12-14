// 连接、加密备份与恢复操作均针对当前保险库，目标库密码与服务器口令分别采集。
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

BoundedScrollView {
    id: sync
    required property var host
    contentWidth: availableWidth
    clip: true
    ColumnLayout {
        width: sync.availableWidth
        spacing: 12
        ColumnLayout {
            Layout.fillWidth: true
            Layout.margins: 24
            spacing: 14
            Label {
                text: qsTr("连接与备份")
                font.pixelSize: 25
                font.bold: true
            }
            PathField {
                objectName: "syncLocation"
                location: vault.location
                plain: true
                Layout.fillWidth: true
                Accessible.name: qsTr("当前保险库")
            }
            Label {
                text: qsTr("连接")
                font.pixelSize: 18
                font.weight: Font.DemiBold
            }
            ActionButton {
                text: qsTr("连接 WebDAV")
                onClicked: host.connectPage()
            }
            Label {
                text: qsTr("浏览器收藏夹")
                font.pixelSize: 18
                font.weight: Font.DemiBold
            }
            Repeater {
                model: ["Edge", "Chrome", "Firefox"]
                RowLayout {
                    required property string modelData
                    required property int index
                    Layout.fillWidth: true
                    Label {
                        Layout.preferredWidth: 80
                        text: modelData
                    }
                    Label {
                        Layout.fillWidth: true
                        text: browserStatus.values[index] || ""
                    }
                    ActionButton {
                        text: qsTr("连接")
                        onClicked: vault.pairBrowser(index)
                    }
                }
            }
            QtObject {
                id: browserStatus
                property var values: vault.browserStates()
            }
            Connections {
                target: vault
                function onBrowserChanged() {
                    browserStatus.values = vault.browserStates();
                }
                function onGuideStep(index, step, path) {
                    guide.browser = ["Edge", "Chrome", "Firefox"][index];
                    guide.step = step;
                    guide.path = path;
                    if (!guide.opened)
                        guide.open();
                }
            }
            Surface {
                Layout.fillWidth: true
                implicitHeight: 62
                RowLayout {
                    anchors.fill: parent
                    anchors.leftMargin: 16
                    anchors.rightMargin: 12
                    spacing: 10
                    UiGlyph { text: "\uE950" }
                    Label { Layout.fillWidth: true; text: qsTr("AI 模型与 API"); font.weight: Font.DemiBold }
                    DialogAction {
                        objectName: "configureAI"
                        compact: false
                        text: qsTr("模型设置")
                        actionIcon: 0xE713
                        enabled: !vault.busy
                        onClicked: aiSettings.begin(false)
                    }
                }
            }
            Label {
                text: qsTr("备份与恢复")
                font.pixelSize: 18
                font.weight: Font.DemiBold
            }
            RowLayout {
                ActionButton {
                    objectName: "backupVault"
                    text: qsTr("完整备份")
                    onClicked: vaultDialog.begin("backup", text)
                }
                ActionButton {
                    objectName: "restoreFileVault"
                    text: qsTr("恢复到新文件")
                    onClicked: vaultDialog.begin("restoreFile", text)
                }
                ActionButton {
                    visible: !/^https?:/i.test(vault.location)
                    objectName: "restoreRemoteVault"
                    text: qsTr("恢复到 WebDAV")
                    onClicked: vaultDialog.begin("restore", text)
                }
            }
            RowLayout {
                Label { text: qsTr("恢复密钥") }
                DialogAction {
                    actionIcon: ActionButton.KeyIcon
                    objectName: "recoveryVault"
                    compact: false
                    text: qsTr("保存恢复密钥")
                    onClicked: vaultDialog.begin("recovery", text)
                }
            }
            Label {
                text: vault.error
                visible: !!text
                wrapMode: Text.Wrap
                Layout.fillWidth: true
                color: "#b23d31"
            }
        }
    }
    AISettingsDialog { id: aiSettings }
    FluentDialog {
        id: guide
        objectName: "browserGuide"
        parent: Overlay.overlay
        anchors.centerIn: parent
        modal: true
        width: 460
        property string step
        property string path
        property string browser
        title: qsTr("连接 ") + browser
        onClosed: vault.guideAction("close")
        contentItem: ColumnLayout {
            Label {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                text: ({
                        start: qsTr("在需要同步的浏览器配置中打开扩展管理页。"),
                        load: guide.browser === "Firefox" ? qsTr("点「临时加载附加组件」，选择下方清单文件。") : qsTr("开启开发者模式，加载下方的已解压扩展目录。"),
                        wait: qsTr("等待扩展完成首次同步…"),
                        done: qsTr("书签同步完成"),
                        expired: qsTr("连接邀请已过期")
                    })[guide.step] || ""
            }
            PathField {
                id: extensionPath
                Layout.fillWidth: true
                visible: !!guide.path && (guide.step === "start" || guide.step === "load")
                location: guide.path
                Accessible.name: qsTr("扩展路径")
            }
            RowLayout {
                Layout.alignment: Qt.AlignRight
                DialogAction {
                    visible: guide.step === "start" || guide.step === "wait"
                    actionIcon: ActionButton.BrowserIcon
                    text: qsTr("打开管理页")
                    onClicked: vault.guideAction("manager")
                }
                DialogAction {
                    visible: guide.step === "start" || guide.step === "wait"
                    actionIcon: ActionButton.LinkIcon
                    text: qsTr("直接连接")
                    highlighted: true
                    onClicked: vault.guideAction("direct")
                }
                DialogAction {
                    visible: guide.step === "load"
                    actionIcon: ActionButton.CopyIcon
                    text: qsTr("复制路径")
                    onClicked: systemUi.copy(extensionPath.text)
                }
                DialogAction {
                    visible: guide.step === "load"
                    actionIcon: ActionButton.ConfirmIcon
                    text: qsTr("已加载")
                    highlighted: true
                    onClicked: vault.guideAction("wait")
                }
                DialogAction {
                    visible: guide.step === "expired"
                    actionIcon: ActionButton.RetryIcon
                    text: qsTr("重新连接")
                    highlighted: true
                    onClicked: vault.guideAction("renew")
                }
            }
        }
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
            server.clear();
            url.clear();
            user.clear();
        }
        contentItem: ColumnLayout {
            FormField {
                id: url
                visible: vaultDialog.operation === "restore"
                Layout.fillWidth: true
                placeholderText: "https://example.com/dav/"
            }
            FormField {
                id: user
                visible: url.visible
                Layout.fillWidth: true
                placeholderText: qsTr("请输入服务器用户名")
            }
            PasswordField {
                id: server
                visible: url.visible
                Layout.fillWidth: true
                placeholderText: qsTr("请输入服务器密码")
            }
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
                    else if (vaultDialog.operation === "restore")
                        vault.restoreRemote(url.text, user.text, server.text, secret.text);
                    else {
                        let file = systemUi.chooseVault(true, vaultDialog.title);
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
