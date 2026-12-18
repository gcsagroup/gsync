// 客户端主窗按解锁代次切换整棵页面，锁屏后释放所有编辑器、预览和选中条目的引用。
import QtQuick
import QtQuick.Controls

DesktopWindow {
    id: root
    objectName: "clientWindow"
    width: 1160
    height: 742
    minimumWidth: 880
    minimumHeight: 570
    title: "Gsync"
    property string route: "start"
    Component.onCompleted: home(true)
    property string file: vault.location
    property bool remote: false
    // 关闭时先遮住工作区，再按完整锁定流程释放库和编辑草稿。普通最小化仍进入任务栏。
    onClosing: close => {
        if (trayAvailable && startup.closeToTray) {
            close.accepted = false;
            root.hide();
            vault.lock();
        }
    }
    // 启动和锁定时可以提示重新连接。用户点主页时，缺少服务器凭据应回到入口页，避免停在同一张表单。
    function home(promptToReconnect) {
        vault.clearError();
        vault.leaveConnection();
        remote = false;
        file = vault.location;
        if (!vault.opened)
            vault.selectHelloFile(file);
        if (!vault.opened && /^https?:/i.test(file)) {
            remote = vault.resumeRemote();
            if (!remote) {
                route = promptToReconnect ? "connect" : "start";
                return;
            }
        }
        route = vault.opened ? "workspace" : file ? "unlock" : "start";
    }
    function connectPage() {
        vault.clearError();
        vault.leaveConnection();
        route = "connect";
    }
    function pick() {
        const selected = systemUi.chooseVault(false, qsTr("打开保险库"), vault.vaultPickerDirectory(file));
        if (selected) {
            vault.clearError();
            vault.leaveConnection();
            pages.active = false;
            file = selected;
            vault.selectHelloFile(file);
            remote = false;
            route = "unlock";
            pages.active = true;
        }
    }
    // 标题栏和托盘共用同一份设置，恢复窗口时不重复打开弹层。
    function openSettings() {
        if (!settings.visible) settings.open()
    }
    // 系统偏好属于当前 Windows 用户。锁定与解锁共用同一个设置入口，不依赖某个库。
    captionAction: Row {
        GlyphButton {
            visible: root.route === "workspace"
            glyph: "\uE72E"
            label: qsTr("锁定")
            onClicked: vault.lock()
        }
        GlyphButton {
            objectName: "openSystemSettings"
            glyph: "\uE713"
            label: qsTr("系统设置")
            ToolTip.visible: hovered
            ToolTip.delay: 400
            ToolTip.text: label
            onClicked: root.openSettings()
        }
    }
    SystemSettings {
        id: settings
    }
    background: Rectangle {
        id: canvas
        // 标题栏和导航共用一块底色，切换工作页时只更新内侧内容。
        readonly property color paper: root.route === "workspace" ? Qt.tint(root.palette.window, Qt.alpha(root.palette.accent, 0.045))
            : Qt.tint(root.palette.window, Qt.alpha(root.palette.base, 0.4))
        gradient: Gradient {
            GradientStop {
                position: 0
                color: root.route === "workspace" ? canvas.paper
                    : Qt.tint(canvas.paper, Qt.alpha(root.palette.accent, 0.05))
            }
            GradientStop { position: 1; color: canvas.paper }
        }
    }
    Loader {
        id: pages
        anchors.fill: parent
        sourceComponent: root.route === "workspace" ? workspace : landing
    }
    Component {
        id: landing
        Landing {
            host: root
            onGenerate: generator.begin(false)
        }
    }
    Component {
        id: workspace
        Workspace {
            host: root
            onGenerate: generator.begin(false)
        }
    }
    Generator {
        id: generator
        parent: Overlay.overlay
    }
    Connections {
        target: vault
        function onLibraryOpened() {
            root.route = "workspace";
        }
        function onLocked() {
            settings.close();
            // 锁定也可能发生在解锁页本身，强制释放仍在输入的凭据和打开的页面弹层。
            generator.candidate = "";
            generator.close();
            pages.active = false;
            root.home(true);
            pages.active = true;
        }
        function onConnected(exists, address) {
            vault.clearError();
            root.remote = true;
            root.file = address;
            root.route = exists ? "unlock" : "create";
        }
        function onNotice(text) {
            report.body = text;
            report.open();
        }
    }
    FluentDialog {
        id: report
        objectName: "operationReport"
        parent: Overlay.overlay
        anchors.centerIn: parent
        title: qsTr("操作结果")
        modal: true
        property string body
        onClosed: body = ""
        width: Math.min(530, root.width - 40)
        contentItem: BoundedScrollView {
            implicitHeight: Math.min(240, info.implicitHeight)
            TextArea {
                id: info
                text: report.body
                readOnly: true
                wrapMode: Text.Wrap
            }
        }
        Connections {
            target: vault
            function onLocked() {
                report.close();
                report.body = "";
            }
        }
    }
}
