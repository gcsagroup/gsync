// 客户端主窗按解锁代次切换整棵页面，锁屏后释放所有编辑器、预览和选中条目的引用。
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.FluentWinUI3 as Fluent
import QtQuick.Layouts

ApplicationWindow {
    id: root
    font.family: "Microsoft YaHei UI"
    objectName: "clientWindow"
    width: 1160
    height: 742
    minimumWidth: 880
    minimumHeight: 570
    visible: true
    title: "PB Sync"
    palette.accent: "#007665"
    property string route: "start"
    Component.onCompleted: home()
    property string file: vault.location
    property bool remote: false
    function home() {
        vault.clearError();
        vault.leaveConnection();
        remote = false;
        file = vault.location;
        let isDav = /^https?:/i.test(file);
        if (!vault.opened && isDav)
            remote = vault.resumeRemote();
        route = vault.opened ? "workspace" : !file ? "start" : isDav && !remote ? "connect" : "unlock";
    }
    function connectPage() {
        vault.clearError();
        vault.leaveConnection();
        route = "connect";
    }
    function pick() {
        let selected = systemUi.chooseFile(false, qsTr("打开保险库"), "PB Sync (*.pbsync)");
        if (selected) {
            vault.clearError();
            vault.leaveConnection();
            pages.active = false;
            file = selected;
            remote = false;
            route = "unlock";
            pages.active = true;
        }
    }
    header: ToolBar {
        visible: root.route !== "workspace"
        RowLayout {
            anchors.fill: parent
            anchors.leftMargin: 24
            anchors.rightMargin: 18
            AppIcon {
                Layout.preferredWidth: 32
                Layout.preferredHeight: 32
            }
            Label {
                text: "PB Sync"
                font.pixelSize: 18
                font.bold: true
            }
            Item {
                Layout.fillWidth: true
            }
            ActionButton {
                objectName: "homeGenerator"
                compact: true
                text: qsTr("密码生成器")
                onClicked: generator.begin(false)
            }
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
            // 锁定也可能发生在解锁页本身，强制释放仍在输入的凭据和打开的页面弹层。
            generator.candidate = "";
            generator.close();
            pages.active = false;
            root.home();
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
        contentItem: ScrollView {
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
