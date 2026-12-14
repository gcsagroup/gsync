// 未解锁页面共用图标、标题和卡片布局。每次换页销毁上一页的密码字段。
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Item {
    id: landing
    required property var host
    signal generate
    readonly property bool starting: host.route === "start"
    function isUrl(s) {
        return /^https?:\/\//i.test(s);
    }
    function createLocal() {
        vault.clearError();
        vault.leaveConnection();
        host.remote = false;
        host.file = "";
        host.route = "create";
    }
    ColumnLayout {
        anchors.centerIn: parent
        anchors.verticalCenterOffset: landing.starting ? -22 : -12
        width: Math.min(landing.starting ? 764 : 616, parent.width - 64)
        spacing: landing.starting ? 28 : 16
        ColumnLayout {
            Layout.alignment: Qt.AlignHCenter
            spacing: landing.starting ? 4 : 8
            AppIcon {
                visible: landing.starting
                Layout.preferredWidth: 84
                Layout.preferredHeight: 84
                Layout.alignment: Qt.AlignHCenter
            }
            Image {
                objectName: "vaultFormIcon"
                visible: !landing.starting
                Layout.alignment: Qt.AlignHCenter
                Layout.preferredWidth: 60
                Layout.preferredHeight: 60
                source: host.route === "create" ? "qrc:/icons/vault-create.svg"
                      : host.route === "connect" ? "qrc:/icons/vault-cloud.svg"
                      : host.route === "unlock" ? "qrc:/icons/vault-lock.svg" : ""
                sourceSize: Qt.size(60 * Screen.devicePixelRatio, 60 * Screen.devicePixelRatio)
                Accessible.ignored: true
            }
            Label {
                Layout.alignment: Qt.AlignHCenter
                text: host.route === "create" ? qsTr("新建保险库")
                    : host.route === "connect" ? qsTr("连接 WebDAV")
                    : host.route === "unlock" ? qsTr("解锁保险库") : host.title
                font.family: landing.starting ? "Segoe UI" : host.font.family
                font.pixelSize: landing.starting ? 32 : 26
                font.weight: Font.DemiBold
            }
        }
        Pane {
            objectName: "vaultPanel"
            Layout.fillWidth: true
            leftPadding: landing.starting ? 0 : 26
            rightPadding: leftPadding
            topPadding: landing.starting ? 0 : 24
            bottomPadding: topPadding
            background: VaultCard { visible: !landing.starting }
            contentItem: Loader {
                sourceComponent: host.route === "start" ? actions : host.route === "connect" ? connectPage : host.route === "create" ? createPage : unlockPage
            }
        }
        RowLayout {
            visible: host.route === "unlock"
            enabled: !vault.busy
            spacing: 12
            VaultAction {
                objectName: "homeCreate"
                artwork: "qrc:/icons/vault-create.svg"
                text: qsTr("新建保险库")
                onClicked: landing.createLocal()
            }
            VaultAction {
                objectName: "homeConnect"
                artwork: "qrc:/icons/vault-cloud.svg"
                text: qsTr("连接 WebDAV")
                onClicked: host.connectPage()
            }
        }
        GeneratorButton {
            objectName: "homeGenerator"
            Layout.alignment: Qt.AlignHCenter
            onClicked: landing.generate()
        }
    }
    Component {
        id: actions
        RowLayout {
            spacing: 16
            uniformCellSizes: true
            VaultAction {
                objectName: "startOpen"
                artwork: "qrc:/icons/vault-open.svg"
                text: qsTr("打开保险库")
                description: qsTr("选择已有的本地保险库")
                onClicked: host.pick()
            }
            VaultAction {
                objectName: "startCreate"
                artwork: "qrc:/icons/vault-create.svg"
                text: qsTr("新建保险库")
                description: qsTr("在本机创建加密文件")
                onClicked: landing.createLocal()
            }
            VaultAction {
                objectName: "startConnect"
                artwork: "qrc:/icons/vault-cloud.svg"
                text: qsTr("连接 WebDAV")
                description: qsTr("访问服务器上的保险库")
                onClicked: host.connectPage()
            }
        }
    }
    component FieldLabel: Label {
        font.pixelSize: 14
        font.weight: Font.DemiBold
    }
    component Feedback: Label {
        objectName: "formFeedback"
        Layout.fillWidth: true
        Layout.preferredWidth: 1
        textFormat: Text.PlainText
        color: palette.window.hslLightness < 0.5 ? "#ffaaa1" : "#ad342a"
        font.pixelSize: 13
        elide: Text.ElideRight
    }
    // 固定操作区宽度，提交中只替换按钮内容，避免图标和文字来回挤动表单。
    component SubmitButton: ActionButton {
        required property string caption
        highlighted: true
        enabled: !vault.busy
        text: vault.busy ? "" : caption
        Accessible.name: caption
        implicitWidth: 112
        BusyIndicator {
            anchors.centerIn: parent
            width: 22
            height: width
            running: vault.busy
        }
    }
    component FormActions: RowLayout {
        id: bar
        required property string caption
        property string validation
        signal submit()
        Layout.fillWidth: true
        Layout.topMargin: 4
        spacing: 10
        Feedback {
            Layout.maximumHeight: UiSize.Form
            text: bar.validation || vault.error
            wrapMode: Text.Wrap
            maximumLineCount: 2
        }
        ActionButton {
            objectName: "formHome"
            actionIcon: ActionButton.HomeIcon
            text: qsTr("返回主页")
            enabled: !vault.busy
            onClicked: landing.host.home(false)
        }
        SubmitButton {
            objectName: "formSubmit"
            caption: bar.caption
            onClicked: bar.submit()
        }
    }

    Component {
        id: unlockPage
        ColumnLayout {
            spacing: 18
            RowLayout {
                spacing: 12
                Image {
                    Layout.preferredWidth: UiSize.Form
                    Layout.preferredHeight: UiSize.Form
                    source: host.remote ? "qrc:/icons/vault-cloud.svg" : "qrc:/icons/vault-open.svg"
                    sourceSize: Qt.size(UiSize.Form * Screen.devicePixelRatio, UiSize.Form * Screen.devicePixelRatio)
                    Accessible.ignored: true
                }
                ColumnLayout {
                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                    spacing: 3
                    Label {
                        objectName: "vaultName"
                        Layout.fillWidth: true
                        text: host.remote ? "WebDAV" : systemUi.fileName(host.file)
                        textFormat: Text.PlainText
                        font.pixelSize: 18
                        font.weight: Font.DemiBold
                        elide: Text.ElideRight
                    }
                    PathField {
                        objectName: "unlockPath"
                        Layout.fillWidth: true
                        plain: true
                        location: host.file
                        Accessible.name: host.remote ? qsTr("远端目录") : qsTr("保险库路径")
                    }
                }
                ActionButton {
                    objectName: "changeVault"
                    implicitWidth: enter.implicitWidth
                    text: qsTr("更换文件")
                    enabled: !vault.busy
                    onClicked: host.pick()
                }
            }
            ColumnLayout {
                spacing: 7
                RowLayout {
                    FieldLabel { text: qsTr("解锁凭据") }
                    Feedback {
                        text: vault.error
                        horizontalAlignment: Text.AlignRight
                    }
                }
                RowLayout {
                    spacing: 10
                    PasswordField {
                        id: credential
                        objectName: "unlockPassword"
                        Layout.fillWidth: true
                        placeholderText: qsTr("请输入主密码或恢复密钥")
                        readOnly: vault.busy
                        onTextEdited: vault.clearError()
                        onAccepted: enter.click()
                    }
                    SubmitButton {
                        id: enter
                        objectName: "unlockSubmit"
                        caption: qsTr("解锁")
                        implicitWidth: 96
                        onClicked: {
                            if (host.remote)
                                vault.openRemote(credential.text, false);
                            else if (landing.isUrl(host.file))
                                host.connectPage();
                            else
                                vault.openLocal(host.file, credential.text, false);
                        }
                    }
                    ActionButton {
                        visible: vault.hello && !host.remote && host.file === vault.location
                        enabled: !vault.busy
                        text: "Windows Hello"
                        onClicked: vault.windowsHello("")
                    }
                }
            }
        }
    }

    Component {
        id: createPage
        ColumnLayout {
            id: creation
            spacing: 18
            function clearFeedback() {
                createActions.validation = "";
                vault.clearError();
            }
            ColumnLayout {
                spacing: 7
                FieldLabel {
                    id: place
                    text: host.remote ? qsTr("远端目录") : qsTr("保存位置")
                }
                RowLayout {
                    spacing: 10
                    PathField {
                        objectName: "createPath"
                        Layout.fillWidth: true
                        Accessible.name: place.text
                        location: host.file
                        placeholderText: qsTr("请选择保存位置")
                    }
                    ActionButton {
                        objectName: "browseVault"
                        visible: !host.remote
                        enabled: !vault.busy
                        text: qsTr("浏览…")
                        onClicked: {
                            const file = systemUi.chooseVault(true, qsTr("新建保险库"));
                            if (file) {
                                host.file = file;
                                creation.clearFeedback();
                                master.forceActiveFocus();
                            }
                        }
                    }
                }
            }
            GridLayout {
                columns: 2
                uniformCellWidths: true
                columnSpacing: 14
                rowSpacing: 7
                FieldLabel { text: qsTr("主密码") }
                FieldLabel { text: qsTr("确认主密码") }
                PasswordField {
                    id: master
                    objectName: "createPassword"
                    Layout.fillWidth: true
                    placeholderText: qsTr("请设置主密码")
                    readOnly: vault.busy
                    onTextEdited: creation.clearFeedback()
                    onAccepted: confirm.forceActiveFocus()
                }
                PasswordField {
                    id: confirm
                    objectName: "createConfirm"
                    Layout.fillWidth: true
                    placeholderText: qsTr("请再次输入主密码")
                    readOnly: vault.busy
                    onTextEdited: creation.clearFeedback()
                    onAccepted: if (!vault.busy) createActions.submit()
                }
            }
            FormActions {
                id: createActions
                caption: qsTr("创建保险库")
                onSubmit: {
                    validation = "";
                    if (!host.file)
                        validation = qsTr("请选择保存位置");
                    else if (!master.text)
                        validation = qsTr("请设置主密码");
                    else if (master.text !== confirm.text)
                        validation = qsTr("两次输入的主密码不一致");
                    else if (host.remote)
                        vault.openRemote(master.text, true);
                    else
                        vault.openLocal(host.file, master.text, true);
                }
            }
        }
    }

    Component {
        id: connectPage
        ColumnLayout {
            spacing: 18
            ColumnLayout {
                spacing: 7
                FieldLabel { text: qsTr("目录地址") }
                FormField {
                    id: url
                    objectName: "davUrl"
                    Layout.fillWidth: true
                    placeholderText: "https://example.com/dav/"
                    text: landing.isUrl(host.file) ? host.file : ""
                    readOnly: vault.busy
                    onTextEdited: {
                        connectActions.validation = "";
                        vault.clearError();
                    }
                    onAccepted: user.forceActiveFocus()
                }
            }
            GridLayout {
                columns: 2
                uniformCellWidths: true
                columnSpacing: 14
                rowSpacing: 7
                FieldLabel { text: qsTr("用户名") }
                FieldLabel { text: qsTr("密码") }
                FormField {
                    id: user
                    objectName: "davUser"
                    Layout.fillWidth: true
                    placeholderText: qsTr("请输入用户名")
                    readOnly: vault.busy
                    onTextEdited: vault.clearError()
                    onAccepted: serverPassword.forceActiveFocus()
                }
                PasswordField {
                    id: serverPassword
                    objectName: "davPassword"
                    Layout.fillWidth: true
                    readOnly: vault.busy
                    onTextEdited: vault.clearError()
                    onAccepted: if (!vault.busy) connectActions.submit()
                }
            }
            FormActions {
                id: connectActions
                caption: qsTr("连接")
                onSubmit: {
                    validation = "";
                    if (!url.text.trim())
                        validation = qsTr("请输入目录地址");
                    else
                        vault.inspect(url.text, user.text, serverPassword.text);
                }
            }
        }
    }
}
