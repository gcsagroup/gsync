// 所有已发布目录同时生效。停服显示相对路径；运行时支持复制、选中和在线调整目录。
import QtQuick
import QtQuick.Controls
// 运行时通过 C++ 选择样式，显式导入让部署工具也能发现对应的插件。
import QtQuick.Controls.FluentWinUI3 as Fluent
import QtQuick.Layouts

DesktopWindow {
    id: root
    objectName: "serviceWindow"
    title: qsTr("Gsync WebDAV 服务")
    width: 850
    height: 660
    minimumWidth: 660
    minimumHeight: 520
    // 编辑中的目录名和移除确认只对原数据目录有效。
    Connections {
        target: service
        function onRootChanged() {
            addRow.visible = false;
            directoryName.clear();
            remove.close();
        }
    }
    onClosing: close => {
        if (trayAvailable) {
            close.accepted = false;
            root.hide();
        }
    }
    // 状态跟随启停操作，波形与静态图标互斥，窗口标题栏只承载系统按钮。
    component ServiceBadge: Rectangle {
        id: badge
        required property bool foreground
        readonly property bool activeService: service.running && !service.stopping
        readonly property bool animate: activeService && foreground
            && (!Qt.MotionPreference || Qt.styleHints.accessibility?.motionPreference !== Qt.MotionPreference.ReducedMotion)
        readonly property color ink: palette.window.hslLightness < 0.5 ? "#86dac7" : palette.accent
        implicitWidth: statusRow.implicitWidth + 22
        implicitHeight: 30
        radius: height / 2
        color: Qt.alpha(activeService ? palette.accent : palette.text, activeService ? 0.10 : 0.055)
        Row {
            id: statusRow
            anchors.centerIn: parent
            spacing: 7
            Image {
                anchors.verticalCenter: parent.verticalCenter
                objectName: "serviceStatusIcon"
                visible: !badge.animate
                source: service.statusIcon
                width: UiGlyph.Action
                height: width
                sourceSize: Qt.size(width * Screen.devicePixelRatio, height * Screen.devicePixelRatio)
                smooth: true
            }
            // 短线只表示服务仍在监听，不表示实时流量。固定画布和文字位置，共用一个时钟。
            Item {
                id: signalWave
                objectName: "servicePulse"
                anchors.verticalCenter: parent.verticalCenter
                width: 23
                height: 18
                visible: badge.animate
                property real phase: 0
                NumberAnimation on phase {
                    from: 0
                    to: 1
                    duration: 1450
                    loops: Animation.Infinite
                    running: badge.animate
                }
                Repeater {
                    model: 5
                    Rectangle {
                        required property int index
                        // 相邻短线错开五分之一个周期，首尾帧连续，收进托盘时停止更新。
                        readonly property real crest: (1 + Math.cos(2 * Math.PI * (signalWave.phase - index / 5))) / 2
                        x: index * 5
                        y: (signalWave.height - height) / 2
                        width: 3
                        height: 5 + 11 * crest
                        radius: width / 2
                        color: badge.ink
                        opacity: 0.48 + 0.52 * crest
                        antialiasing: true
                    }
                }
            }
            Label {
                objectName: "serviceStatus"
                anchors.verticalCenter: parent.verticalCenter
                text: service.statusText
                font.weight: Font.DemiBold
                color: badge.activeService ? badge.ink : palette.text
            }
        }
    }
    BoundedScrollView {
        id: scroll
        objectName: "serviceScroll"
        anchors.fill: parent
        contentWidth: availableWidth
        clip: true
        ColumnLayout {
            width: scroll.availableWidth
            spacing: 0
            ColumnLayout {
                Layout.fillWidth: true
                Layout.margins: 24
                spacing: 14
                Surface {
                    Layout.fillWidth: true
                    implicitHeight: config.implicitHeight + 32
                    GridLayout {
                        id: config
                        anchors.fill: parent
                        anchors.margins: 16
                        columns: 2
                        columnSpacing: 12
                        rowSpacing: 8
                        Label {
                            text: qsTr("服务设置")
                            font.pixelSize: 18
                            font.weight: Font.DemiBold
                            Layout.fillWidth: true
                        }
                        Switch {
                            id: https
                            text: "HTTPS"
                            Accessible.name: qsTr("启用 HTTPS")
                            Layout.alignment: Qt.AlignRight
                            Layout.maximumWidth: 132
                            enabled: !service.running
                        }
                        Label {
                            text: qsTr("监听地址")
                        }
                        Label {
                            text: qsTr("端口")
                        }
                        BoundedComboBox {
                            id: address
                            objectName: "listenAddress"
                            Layout.fillWidth: true
                            enabled: !service.running
                            model: service.addresses(https.checked)
                        }
                        FormField {
                            id: port
                            objectName: "listenPort"
                            Layout.fillWidth: true
                            Layout.preferredWidth: 132
                            Layout.maximumWidth: 132
                            enabled: !service.running
                            text: "49178"
                            validator: IntValidator {
                                bottom: 1
                                top: 65535
                            }
                        }
                        Label {
                            text: qsTr("数据目录")
                            Layout.columnSpan: 2
                        }
                        PathField {
                            id: folder
                            objectName: "serviceDirectory"
                            Layout.fillWidth: true
                            enabled: !service.running
                            readOnly: false
                            location: service.root
                            placeholderText: qsTr("请选择数据目录")
                            // 输入时立即隐藏旧地址，短暂停顿或离开输入框后再读取新位置。
                            function applyLocation() {
                                pending.stop();
                                if (text !== service.root)
                                    service.selectRoot(text);
                            }
                            onTextEdited: {
                                addRow.visible = false;
                                directoryName.clear();
                                pending.restart();
                            }
                            onEditingFinished: applyLocation()
                            Timer {
                                id: pending
                                interval: 400
                                onTriggered: folder.applyLocation()
                            }
                        }
                        ActionButton {
                            objectName: "browseServiceDirectory"
                            text: qsTr("浏览…")
                            Layout.fillWidth: true
                            Layout.preferredWidth: 132
                            Layout.maximumWidth: 132
                            enabled: !service.running
                            onClicked: {
                                let f = systemUi.chooseFolder(folder.text);
                                if (f)
                                    service.selectRoot(folder.nativePath(f));
                            }
                        }
                        RowLayout {
                            Layout.fillWidth: true
                            Layout.columnSpan: 2
                            spacing: 12
                            ColumnLayout {
                                Layout.fillWidth: true
                                Label {
                                    text: qsTr("用户名")
                                }
                                FormField {
                                    id: user
                                    objectName: "serviceUser"
                                    Layout.fillWidth: true
                                    enabled: !service.running
                                    placeholderText: qsTr("请输入用户名")
                                }
                            }
                            ColumnLayout {
                                Layout.fillWidth: true
                                Label {
                                    text: qsTr("密码")
                                }
                                PasswordField {
                                    id: pass
                                    objectName: "servicePassword"
                                    Layout.fillWidth: true
                                    enabled: !service.running
                                }
                            }
                        }
                        RowLayout {
                            spacing: 12
                            ActionButton {
                                objectName: "toggleService"
                                text: service.running ? qsTr("停止服务") : qsTr("启动服务")
                                highlighted: true
                                enabled: !service.stopping
                                onClicked: {
                                    if (service.running)
                                        service.stop();
                                    else {
                                        folder.applyLocation();
                                        service.start(https.checked, address.currentText, Number(port.text), user.text, pass.text);
                                    }
                                }
                            }
                            ServiceBadge {
                                objectName: "serviceBadge"
                                foreground: root.visible && root.visibility !== Window.Minimized
                            }
                        }
                        ActionButton {
                            objectName: "exitService"
                            text: qsTr("退出程序")
                            Layout.alignment: Qt.AlignRight
                            Layout.maximumWidth: 132
                            onClicked: Qt.quit()
                        }
                    }
                }
                Surface {
                    Layout.fillWidth: true
                    implicitHeight: connections.implicitHeight + 32
                    ColumnLayout {
                        id: connections
                        anchors.fill: parent
                        anchors.margins: 16
                        spacing: 8
                        Label {
                            text: qsTr("连接地址")
                            font.pixelSize: 18
                            font.weight: Font.DemiBold
                        }
                        Repeater {
                            model: folder.text === service.root ? service.routes : []
                            RowLayout {
                                required property var modelData
                                Layout.fillWidth: true
                                Label {
                                    Layout.preferredWidth: 116
                                    text: modelData.name || qsTr("默认目录")
                                    elide: Text.ElideRight
                                }
                                PathField {
                                    objectName: "davAddress-" + modelData.name
                                    Layout.fillWidth: true
                                    location: modelData.url
                                    Accessible.name: qsTr("连接地址")
                                }
                                GlyphButton {
                                    objectName: "copyDavAddress-" + modelData.name
                                    compact: false
                                    enabled: service.running && !service.stopping
                                    glyph: "\uE8C8"
                                    label: qsTr("复制连接地址")
                                    onClicked: systemUi.copy(modelData.url)
                                }
                                GlyphButton {
                                    compact: false
                                    enabled: service.directoriesReady && !service.stopping
                                    objectName: modelData.name ? "removeDavDirectory-" + modelData.name : "addDavDirectory"
                                    glyph: modelData.name ? "\uE711" : "\uE710"
                                    label: modelData.name ? qsTr("移除目录") : qsTr("添加目录")
                                    onClicked: {
                                        if (!modelData.name) {
                                            addRow.visible = true;
                                            directoryName.forceActiveFocus();
                                        } else {
                                            remove.name = modelData.name;
                                            remove.open();
                                        }
                                    }
                                }
                            }
                        }
                        RowLayout {
                            id: addRow
                            visible: false
                            Layout.fillWidth: true
                            FormField {
                                id: directoryName
                                objectName: "davDirectoryName"
                                Layout.fillWidth: true
                                placeholderText: qsTr("请输入目录名")
                                onAccepted: add.clicked()
                            }
                            ActionButton {
                                objectName: "cancelDavDirectory"
                                text: qsTr("取消")
                                actionIcon: ActionButton.CancelIcon
                                onClicked: {
                                    directoryName.clear();
                                    addRow.visible = false;
                                }
                            }
                            ActionButton {
                                id: add
                                objectName: "confirmDavDirectory"
                                text: qsTr("确认添加")
                                actionIcon: ActionButton.ConfirmIcon
                                highlighted: true
                                onClicked: {
                                    if (service.directory(directoryName.text, true)) {
                                        directoryName.clear();
                                        addRow.visible = false;
                                    }
                                }
                            }
                        }
                    }
                }
                Label {
                    Layout.fillWidth: true
                    Layout.minimumHeight: 24
                    text: service.error
                    color: "#b23d31"
                    wrapMode: Text.Wrap
                }
            }
        }
    }
    ConfirmDialog {
        id: remove
        objectName: "removeDavDialog"
        property string name
        title: qsTr("移除连接地址？")
        parent: Overlay.overlay
        anchors.centerIn: parent
        modal: true
        confirmText: qsTr("移除目录")
        confirmIcon: ActionButton.DeleteIcon
        Label {
            text: remove.name
        }
        onAccepted: service.directory(remove.name, false)
    }
}
