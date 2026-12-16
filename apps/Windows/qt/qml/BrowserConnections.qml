// 浏览器列表和配对向导共享同一组通道索引。只有点连接才向会话请求配对。
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

ColumnLayout {
    id: browsers
    objectName: "browserConnections"
    property var states: vault.browserStates()
    spacing: 0

    Repeater {
        model: browsers.states.length
        RowLayout {
            required property int index
            readonly property var channel: browsers.states[index]
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.preferredHeight: 1
            spacing: 12
            Item {
                implicitWidth: 32
                implicitHeight: 32
                Image {
                    id: logo
                    anchors.fill: parent
                    source: channel.icon
                    fillMode: Image.PreserveAspectFit
                    Accessible.ignored: true
                }
                UiGlyph {
                    anchors.centerIn: parent
                    visible: logo.status !== Image.Ready
                    text: "\uE774"
                    font.pixelSize: 25
                    color: Qt.alpha(palette.text, 0.62)
                }
            }
            ColumnLayout {
                spacing: 4
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                Label {
                    text: channel.name
                    font.pixelSize: 16
                    font.weight: Font.DemiBold
                }
                Label {
                    id: status
                    objectName: "browserStatus" + index
                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                    text: channel.status
                    textFormat: Text.PlainText
                    color: channel.synced ? (palette.window.hslLightness < 0.5 ? "#86dac7" : palette.accent)
                                          : Qt.alpha(palette.text, 0.66)
                    font.pixelSize: 13
                    wrapMode: Text.Wrap
                    maximumLineCount: 2
                    elide: Text.ElideRight
                }
            }
            ActionButton {
                objectName: "connectBrowser" + index
                horizontalPadding: 10
                text: channel.synced ? qsTr("重新连接") : qsTr("连接")
                Accessible.name: qsTr("%1 %2").arg(text).arg(channel.name)
                Accessible.description: status.text
                enabled: channel.available && !vault.busy
                onClicked: vault.pairBrowser(index)
            }
        }
    }
    Connections {
        // 安装或卸载后回到本页即可刷新可用性，检测本身不会创建配对邀请。
        target: Qt.application
        function onStateChanged() {
            if (Qt.application.state === Qt.ApplicationActive)
                browsers.states = vault.browserStates();
        }
    }
    Connections {
        target: vault
        function onBrowserChanged() {
            browsers.states = vault.browserStates();
        }
        function onGuideStep(index, step, path) {
            guide.browser = browsers.states[index].name;
            guide.step = step;
            guide.path = path;
            if (!guide.opened)
                guide.open();
        }
    }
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
        readonly property bool connecting: step === "resume" || step === "direct" || step === "wait"
        readonly property string manualSync: qsTr("在 %1 中打开 Gsync 扩展，选择「本机配对」，点击「同步收藏夹」。").arg(browser)
        readonly property string reloadHint: browser === "Firefox" ? qsTr("重启 Firefox 后需重新临时加载扩展。") : ""
        title: qsTr("连接 ") + browser
        onClosed: vault.guideAction("close")
        contentItem: ColumnLayout {
            Label {
                objectName: "browserGuideHint"
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                text: ({
                        start: qsTr("首次使用请打开管理页，加载 Gsync 扩展。"),
                        load: guide.browser === "Firefox" ? qsTr("点「临时加载附加组件」，选择下方清单文件。") : qsTr("开启开发者模式，加载下方的已解压扩展目录。"),
                        wait: qsTr("等待首次同步。若没有响应，请") + guide.manualSync,
                        direct: guide.manualSync + guide.reloadHint,
                        resume: qsTr("打开上次配对的浏览器配置后，扩展会自动同步。要立即同步，请") + guide.manualSync + guide.reloadHint,
                        paired: qsTr("已配对，正在同步收藏夹。请保持保险库解锁。"),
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
                    visible: guide.step === "start" || guide.connecting
                    actionIcon: ActionButton.BrowserIcon
                    text: qsTr("打开管理页")
                    highlighted: guide.step === "start"
                    onClicked: vault.guideAction("manager")
                }
                DialogAction {
                    objectName: "browserDirect"
                    visible: guide.step === "start"
                    actionIcon: ActionButton.LinkIcon
                    text: qsTr("已安装，直接连接")
                    onClicked: vault.guideAction("direct")
                }
                DialogAction {
                    objectName: "openBrowser"
                    visible: guide.connecting
                    actionIcon: ActionButton.StartIcon
                    text: qsTr("打开 %1").arg(guide.browser)
                    onClicked: vault.guideAction("open")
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
}
