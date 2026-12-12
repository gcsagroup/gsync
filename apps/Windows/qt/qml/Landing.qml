// 开始、解锁、新建与连接共享卡片宽度及校验区。每次换页销毁上一页的密码字段。
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Item {
    id: landing
    required property var host
    function isUrl(s) {
        return /^https?:\/\//i.test(s);
    }
    function createLocal() {
        vault.clearError();
        host.remote = false;
        host.file = "";
        host.route = "create";
    }
    ColumnLayout {
        anchors.centerIn: parent
        width: Math.min(780, parent.width - 72)
        spacing: 14
        Label {
            text: ({
                    start: qsTr("开始使用"),
                    unlock: qsTr("解锁保险库"),
                    create: qsTr("新建保险库"),
                    connect: "WebDAV"
                })[host.route] || ""
            font.pixelSize: 26
            font.weight: Font.DemiBold
        }
        Loader {
            Layout.fillWidth: true
            sourceComponent: host.route === "start" ? actions : host.route === "connect" ? connectPage : host.route === "create" ? createPage : unlockPage
        }
        RowLayout {
            visible: host.route === "unlock"
            Button {
                objectName: "homeCreate"
                Layout.fillWidth: true
                text: qsTr("新建保险库")
                onClicked: landing.createLocal()
            }
            Button {
                objectName: "homeConnect"
                Layout.fillWidth: true
                text: qsTr("连接 WebDAV")
                onClicked: host.connectPage()
            }
        }
    }
    Component {
        id: actions
        RowLayout {
            spacing: 12
            Repeater {
                model: [qsTr("打开保险库"), qsTr("新建保险库"), qsTr("连接 WebDAV")]
                Button {
                    required property int index
                    required property string modelData
                    Layout.fillWidth: true
                    Layout.preferredWidth: 1
                    implicitHeight: 110
                    contentItem: Column {
                        spacing: 8
                        Text {
                            anchors.horizontalCenter: parent.horizontalCenter
                            text: ["\uE8E5", "\uE710", "\uE774"][index]
                            font.family: "Segoe MDL2 Assets"
                            font.pixelSize: 22
                            color: palette.accent
                        }
                        Label {
                            anchors.horizontalCenter: parent.horizontalCenter
                            text: modelData
                            font.bold: true
                        }
                    }
                    onClicked: {
                        if (index === 0)
                            host.pick();
                        else if (index === 1)
                            landing.createLocal();
                        else
                            host.connectPage();
                    }
                }
            }
        }
    }
    Component {
        id: unlockPage
        Surface {
            implicitHeight: unlockColumn.implicitHeight + 48
            ColumnLayout {
                id: unlockColumn
                anchors.fill: parent
                anchors.margins: 24
                spacing: 10
                Label {
                    text: landing.isUrl(host.file) ? "WebDAV" : systemUi.fileName(host.file)
                    font.pixelSize: 20
                    font.bold: true
                }
                RowLayout {
                    Label {
                        Layout.fillWidth: true
                        text: host.file
                        elide: Text.ElideMiddle
                    }
                    Button {
                        text: qsTr("更换文件")
                        enabled: !vault.busy
                        onClicked: host.pick()
                    }
                }
                Label {
                    text: vault.error || qsTr("解锁凭据")
                    color: vault.error ? "#b23d31" : palette.text
                }
                RowLayout {
                    PasswordField {
                        id: credential
                        objectName: "unlockPassword"
                        Layout.fillWidth: true
                        placeholderText: qsTr("请输入主密码或恢复密钥")
                        onAccepted: enter.clicked()
                    }
                    Button {
                        id: enter
                        objectName: "unlockSubmit"
                        highlighted: true
                        enabled: !vault.busy
                        text: vault.busy ? "" : qsTr("解锁")
                        implicitWidth: 92
                        Accessible.name: qsTr("解锁")
                        BusyIndicator {
                            anchors.centerIn: parent
                            width: 22
                            height: 22
                            running: vault.busy
                        }
                        onClicked: {
                            if (host.remote)
                                vault.openRemote(credential.text, false);
                            else if (landing.isUrl(host.file))
                                host.connectPage();
                            else
                                vault.openLocal(host.file, credential.text, false);
                        }
                    }
                    Button {
                        visible: vault.hello && !host.remote && host.file === vault.location
                        text: "Windows Hello"
                        onClicked: vault.windowsHello("")
                    }
                }
            }
        }
    }
    Component {
        id: createPage
        Surface {
            implicitHeight: newColumn.implicitHeight + 48
            property string validation
            ColumnLayout {
                id: newColumn
                anchors.fill: parent
                anchors.margins: 24
                spacing: 9
                Label {
                    text: host.remote ? qsTr("远端目录") : qsTr("保存位置")
                    font.bold: true
                }
                RowLayout {
                    Label {
                        Layout.fillWidth: true
                        elide: Text.ElideMiddle
                        text: host.file || qsTr("选择 .pbsync 文件的保存位置")
                    }
                    Button {
                        visible: !host.remote
                        text: qsTr("浏览…")
                        onClicked: {
                            let file = systemUi.chooseFile(true, qsTr("新建保险库"), "PB Sync (*.pbsync)");
                            if (file)
                                host.file = file;
                        }
                    }
                }
                RowLayout {
                    Layout.fillWidth: true
                    spacing: 12
                    ColumnLayout {
                        Layout.fillWidth: true
                        Label {
                            text: qsTr("主密码")
                        }
                        PasswordField {
                            id: master
                            objectName: "createPassword"
                            Layout.fillWidth: true
                            placeholderText: qsTr("请设置主密码")
                        }
                    }
                    ColumnLayout {
                        Layout.fillWidth: true
                        Label {
                            text: qsTr("确认主密码")
                        }
                        PasswordField {
                            id: confirm
                            objectName: "createConfirm"
                            Layout.fillWidth: true
                            placeholderText: qsTr("请再次输入主密码")
                            onAccepted: submit.clicked()
                        }
                    }
                }
                Label {
                    Layout.fillWidth: true
                    Layout.minimumHeight: 22
                    text: newColumn.parent.validation || vault.error
                    color: "#b23d31"
                    wrapMode: Text.Wrap
                }
                RowLayout {
                    Layout.alignment: Qt.AlignRight
                    Button {
                        objectName: "formBack"
                        text: qsTr("返回")
                        enabled: !vault.busy
                        onClicked: host.home()
                    }
                    Button {
                        id: submit
                        highlighted: true
                        text: qsTr("创建保险库")
                        enabled: !vault.busy
                        onClicked: {
                            let issue = !host.file ? qsTr("请选择保存位置") : !master.text ? qsTr("请设置主密码") : master.text !== confirm.text ? qsTr("两次输入的密码不同") : "";
                            newColumn.parent.validation = issue;
                            if (!issue) {
                                if (host.remote)
                                    vault.openRemote(master.text, true);
                                else
                                    vault.openLocal(host.file, master.text, true);
                            }
                        }
                    }
                }
            }
        }
    }
    Component {
        id: connectPage
        Surface {
            implicitHeight: dav.implicitHeight + 48
            ColumnLayout {
                id: dav
                anchors.fill: parent
                anchors.margins: 24
                spacing: 8
                Label {
                    text: qsTr("地址")
                    font.bold: true
                }
                TextField {
                    id: url
                    Layout.fillWidth: true
                    placeholderText: "https://example.com/dav/"
                    text: landing.isUrl(host.file) ? host.file : ""
                }
                RowLayout {
                    ColumnLayout {
                        Layout.fillWidth: true
                        Label {
                            text: qsTr("用户名")
                        }
                        TextField {
                            id: user
                            Layout.fillWidth: true
                            placeholderText: qsTr("请输入用户名")
                        }
                    }
                    ColumnLayout {
                        Layout.fillWidth: true
                        Label {
                            text: qsTr("密码")
                        }
                        PasswordField {
                            id: serverPassword
                            objectName: "davPassword"
                            Layout.fillWidth: true
                            onAccepted: connectButton.clicked()
                        }
                    }
                }
                Label {
                    Layout.minimumHeight: 22
                    Layout.fillWidth: true
                    text: vault.error
                    color: "#b23d31"
                    wrapMode: Text.Wrap
                }
                RowLayout {
                    Layout.alignment: Qt.AlignRight
                    Button {
                        objectName: "formBack"
                        text: qsTr("返回")
                        enabled: !vault.busy
                        onClicked: host.home()
                    }
                    Button {
                        id: connectButton
                        text: qsTr("连接")
                        highlighted: true
                        enabled: !vault.busy
                        onClicked: vault.inspect(url.text, user.text, serverPassword.text)
                    }
                }
            }
        }
    }
}
