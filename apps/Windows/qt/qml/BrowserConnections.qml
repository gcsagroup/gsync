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
}
