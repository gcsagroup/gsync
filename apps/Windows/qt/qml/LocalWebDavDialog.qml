// 本地库保持打开。只读探测与用户确认分两步，确认页使用已经检查过的服务器和地址。
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

FluentDialog {
    id: dialog
    objectName: "localWebDavDialog"
    readonly property var channel: vault.webDavSync
    property bool checkedTarget: false
    property bool existing: false
    property string warning: ""
    component FieldLabel: Label {
        font.pixelSize: 14
        font.weight: Font.DemiBold
    }
    parent: Overlay.overlay
    anchors.centerIn: parent
    width: Math.min(514, parent.width - 32)
    title: !checkedTarget ? qsTr("开启 WebDAV 同步") : existing ? qsTr("连接已有保险库") : qsTr("将当前保险库同步到空目录？")
    modal: true
    closeEnabled: !channel.busy
    closePolicy: channel.busy ? Popup.NoAutoClose : Popup.CloseOnEscape
    onOpened: url.forceActiveFocus()
    onClosed: {
        channel.cancel();
        url.clear();
        user.clear();
        server.clear();
        master.clear();
        warning = "";
        checkedTarget = false;
    }
    function submit() {
        if (channel.busy)
            return;
        warning = "";
        if (checkedTarget) {
            if (!master.length)
                warning = existing ? qsTr("请输入远端主密码或恢复密钥") : qsTr("请输入当前主密码");
            else
                channel.confirm(master.text);
        } else if (!url.text.trim()) {
            warning = qsTr("请输入 WebDAV 目录地址");
        } else {
            channel.inspect(url.text, user.text, server.text);
        }
    }
    Connections {
        target: dialog.channel
        function onInspected(existing) {
            dialog.existing = existing;
            dialog.checkedTarget = true;
            server.revealed = false;
            Qt.callLater(() => master.forceActiveFocus());
        }
        function onEstablished() { dialog.accept(); }
        function onChanged() { dialog.warning = dialog.channel.error; }
    }

    contentItem: ColumnLayout {
        spacing: 15
        enabled: !dialog.channel.busy
        palette.disabled.text: dialog.palette.text
        palette.disabled.base: dialog.palette.base
        palette.disabled.windowText: dialog.palette.windowText
        palette.disabled.buttonText: dialog.palette.buttonText
        palette.disabled.placeholderText: dialog.palette.buttonText
        palette.disabled.accent: dialog.palette.accent
        Rectangle {
            Layout.fillWidth: true
            implicitHeight: 68
            color: Qt.alpha(dialog.palette.accent, 0.065)
            radius: 9
            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: 14
                anchors.rightMargin: 14
                spacing: 12
                Image {
                    source: "qrc:/icons/vault-open.svg"
                    Layout.preferredWidth: 34
                    Layout.preferredHeight: 34
                    sourceSize: Qt.size(34 * Screen.devicePixelRatio, 34 * Screen.devicePixelRatio)
                    Accessible.ignored: true
                }
                ColumnLayout {
                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                    spacing: 2
                    Label {
                        Layout.fillWidth: true
                        Layout.minimumWidth: 0
                        text: systemUi.fileName(vault.location)
                        textFormat: Text.PlainText
                        font.pixelSize: 16
                        font.weight: Font.DemiBold
                        elide: Text.ElideRight
                    }
                    PathField {
                        Layout.fillWidth: true
                        Layout.minimumWidth: 0
                        plain: true
                        location: vault.location
                        Accessible.name: qsTr("本地保险库")
                    }
                }
            }
        }
        GridLayout {
            Layout.fillWidth: true
            visible: !dialog.checkedTarget
            columns: 2
            uniformCellWidths: true
            rowSpacing: 7
            columnSpacing: 12
            FieldLabel { text: qsTr("WebDAV 目录地址"); Layout.columnSpan: 2 }
            FormField {
                id: url
                objectName: "syncUrl"
                Layout.columnSpan: 2
                Layout.fillWidth: true
                Layout.bottomMargin: 6
                placeholderText: "https://example.com/dav/"
                muted: false
                onAccepted: user.forceActiveFocus()
                onTextEdited: dialog.warning = ""
            }
            FieldLabel { text: qsTr("用户名") }
            FieldLabel { text: qsTr("密码") }
            FormField {
                id: user
                objectName: "syncUser"
                Layout.fillWidth: true
                placeholderText: qsTr("请输入用户名")
                muted: false
                onAccepted: server.forceActiveFocus()
                onTextEdited: dialog.warning = ""
            }
            PasswordField {
                id: server
                objectName: "syncServerPassword"
                Layout.fillWidth: true
                muted: false
                onAccepted: dialog.submit()
                onTextEdited: dialog.warning = ""
            }
        }
        ColumnLayout {
            Layout.fillWidth: true
            visible: dialog.checkedTarget
            spacing: 7
            FieldLabel { text: qsTr("同步目录") }
            PathField {
                objectName: "syncTarget"
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                location: dialog.channel.address
                plain: true
                font.pixelSize: 14
                Accessible.name: qsTr("同步目录")
            }
            Label {
                Layout.fillWidth: true
                Layout.topMargin: 4
                Layout.bottomMargin: 7
                wrapMode: Text.Wrap
                text: dialog.existing ? qsTr("仅可同步同一个保险库。验证后会合并两端的改动。")
                                      : qsTr("远端将沿用当前主密码。你仍使用本地库，解锁后自动双向同步。")
            }
            FieldLabel { text: dialog.existing ? qsTr("远端解锁凭据") : qsTr("确认当前主密码") }
            PasswordField {
                id: master
                objectName: "syncMaster"
                Layout.fillWidth: true
                placeholderText: dialog.existing ? qsTr("请输入远端主密码或恢复密钥") : qsTr("请输入本地保险库主密码")
                muted: false
                onTextEdited: dialog.warning = ""
                onAccepted: dialog.submit()
            }
        }
        Label {
            objectName: "syncWarning"
            Layout.fillWidth: true
            Layout.minimumWidth: 0
            Layout.preferredHeight: Math.max(20, implicitHeight)
            text: dialog.warning || (dialog.checkedTarget ? qsTr("此 Windows 账号将记住同步连接。") : "")
            textFormat: Text.PlainText
            font.pixelSize: 13
            color: dialog.warning ? (palette.window.hslLightness < 0.5 ? "#ff9e91" : "#b23d31") : Qt.alpha(palette.text, 0.64)
            wrapMode: Text.Wrap
        }
        RowLayout {
            Layout.alignment: Qt.AlignRight
            spacing: 10
            DialogAction {
                objectName: "backToSyncSettings"
                visible: dialog.checkedTarget
                actionIcon: ActionButton.BackIcon
                text: qsTr("返回")
                onClicked: {
                    dialog.channel.cancel();
                    master.clear();
                    dialog.checkedTarget = false;
                    url.forceActiveFocus();
                }
            }
            DialogAction {
                objectName: "submitLocalSync"
                highlighted: true
                actionIcon: dialog.checkedTarget ? 0xE895 : ActionButton.LinkIcon
                text: dialog.checkedTarget ? qsTr("确认同步") : qsTr("连接")
                onClicked: dialog.submit()
                contentItem.opacity: dialog.channel.busy ? 0 : 1
                background: Rectangle { radius: 7; color: parent.palette.accent; opacity: parent.down ? 0.8 : parent.hovered ? 0.9 : 1 }
                Image {
                    anchors.centerIn: parent
                    visible: dialog.channel.busy
                    source: "qrc:/icons/submit-progress.svg"
                    sourceSize: Qt.size(20, 20)
                    RotationAnimation on rotation {
                        from: 0
                        to: 360
                        duration: 850
                        running: dialog.channel.busy
                        loops: Animation.Infinite
                    }
                }
            }
        }
    }
}
