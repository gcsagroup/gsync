// 仅用于本地库启用 Windows Hello。预检不收集密码，系统确认后才关闭弹窗并点亮侧栏开关。
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

FluentDialog {
    id: dialog
    objectName: "helloPrompt"
    parent: Overlay.overlay
    anchors.centerIn: parent
    width: Math.min(420, parent.width - 32)
    modal: true
    title: "Windows Hello"
    closePolicy: Popup.CloseOnEscape
    property string phase: "checking"
    readonly property bool credentialsVisible: phase === "ready" || phase === "verifying"
    property string warning: ""
    property bool showSettings: false
    function check() {
        phase = "checking";
        warning = "";
        showSettings = false;
        vault.setupWindowsHello("");
    }
    function submit() {
        if (phase !== "ready" || !verify.length)
            return;
        phase = "verifying";
        warning = "";
        vault.setupWindowsHello(verify.text);
        verify.clear();
    }
    onAboutToShow: check()
    onOpened: if (phase === "ready") verify.forceActiveFocus()
    // 退出动画开始即撤销，防止用户关窗后才收到系统验证成功的回执。
    onAboutToHide: {
        vault.cancelHelloSetup();
        verify.clear();
    }
    Connections {
        target: vault
        function onHelloSetupFinished(error, showSettings) {
            if (vault.hello) {
                dialog.accept();
                return;
            }
            dialog.warning = error;
            dialog.showSettings = showSettings;
            dialog.phase = showSettings || (error && dialog.phase === "checking") ? "unavailable" : "ready";
            if (dialog.opened && dialog.phase === "ready")
                verify.forceActiveFocus();
        }
    }
    // 检查结果、密码框分时使用同一行，等候验证或显示错误时按钮保持原位。
    contentItem: ColumnLayout {
        spacing: 18
        Label {
            objectName: "helloFeedback"
            visible: !dialog.credentialsVisible
            Layout.fillWidth: true
            Layout.minimumWidth: 0
            Layout.minimumHeight: UiSize.Form
            textFormat: Text.PlainText
            wrapMode: Text.Wrap
            verticalAlignment: Text.AlignVCenter
            text: dialog.warning || qsTr("正在检查 Windows Hello…")
        }
        PasswordField {
            id: verify
            objectName: "helloPassword"
            Layout.fillWidth: true
            visible: dialog.credentialsVisible
            enabled: dialog.phase === "ready"
            placeholderText: qsTr("请输入保险库主密码")
            onTextEdited: dialog.warning = ""
            onAccepted: dialog.submit()
        }
        RowLayout {
            Layout.fillWidth: true
            Layout.minimumHeight: UiSize.Compact
            spacing: 10
            Label {
                objectName: "helloStatus"
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                textFormat: Text.PlainText
                font.pixelSize: 13
                wrapMode: Text.Wrap
                color: dialog.warning ? (palette.window.hslLightness < 0.5 ? "#ffaaa1" : "#ad342a")
                                      : Qt.alpha(palette.text, 0.68)
                text: !dialog.credentialsVisible ? "" : dialog.warning
                    || (dialog.phase === "verifying" ? qsTr("请按 Windows 安全窗口的提示完成验证。")
                                                     : qsTr("此 Windows 账号将记住当前保险库。"))
            }
            DialogAction {
                objectName: "helloRetry"
                visible: dialog.phase === "unavailable"
                text: qsTr("重新检查")
                actionIcon: ActionButton.RetryIcon
                highlighted: !dialog.showSettings
                onClicked: dialog.check()
            }
            DialogAction {
                objectName: "helloSignInOptions"
                visible: dialog.showSettings
                highlighted: true
                text: qsTr("打开登录选项")
                actionIcon: 0xE713
                onClicked: {
                    // 只在明确点击时打开系统设置，不传入库路径或凭据，也不启动注册向导。
                    if (!Qt.openUrlExternally("ms-settings:signinoptions"))
                        dialog.warning = qsTr("无法打开登录选项。请前往 Windows 设置 → 账户 → 登录选项。");
                }
            }
            DialogAction {
                objectName: "helloEnable"
                visible: dialog.credentialsVisible
                enabled: dialog.phase === "ready" && verify.length > 0
                text: dialog.phase === "verifying" ? qsTr("验证中…") : qsTr("启用")
                actionIcon: ActionButton.ConfirmIcon
                highlighted: true
                onClicked: dialog.submit()
            }
        }
    }
}
