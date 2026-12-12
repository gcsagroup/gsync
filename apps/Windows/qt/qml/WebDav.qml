// 所有已发布目录同时生效。停服显示相对路径；运行时支持复制、选中和在线调整目录。
import QtQuick
import QtQuick.Controls
import QtQuick.Controls.FluentWinUI3 as Fluent
import QtQuick.Layouts

ApplicationWindow {
    id: root
    font.family: "Microsoft YaHei UI"
    objectName: "serviceWindow"
    title: qsTr("PB Sync WebDAV 服务")
    width: 850
    height: 660
    minimumWidth: 660
    minimumHeight: 520
    visible: true
    palette.accent: "#007665"
    onClosing: close => {
        if (trayAvailable) {
            close.accepted = false;
            root.hide();
        }
    }
    ScrollView {
        id: scroll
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
                RowLayout {
                    Layout.fillWidth: true
                    AppIcon {
                        Layout.preferredWidth: 36
                        Layout.preferredHeight: 36
                    }
                    Label {
                        Layout.fillWidth: true
                        text: root.title
                        font.pixelSize: 24
                        font.bold: true
                    }
                    Label {
                        objectName: "serviceStatus"
                        text: service.stopping ? qsTr("正在停止") : service.running ? qsTr("运行中") : qsTr("已停止")
                        color: service.running ? palette.accent : palette.text
                    }
                }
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
                        ComboBox {
                            id: address
                            objectName: "listenAddress"
                            Layout.fillWidth: true
                            enabled: !service.running
                            model: service.addresses(https.checked)
                        }
                        TextField {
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
                        TextField {
                            id: folder
                            Layout.fillWidth: true
                            enabled: !service.running
                            text: service.root
                            placeholderText: qsTr("请选择数据目录")
                        }
                        Button {
                            text: qsTr("浏览…")
                            Layout.fillWidth: true
                            Layout.preferredWidth: 132
                            Layout.maximumWidth: 132
                            enabled: !service.running
                            onClicked: {
                                let f = systemUi.chooseFolder(folder.text);
                                if (f)
                                    folder.text = f;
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
                                TextField {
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
                        Button {
                            objectName: "toggleService"
                            text: service.running ? qsTr("停止服务") : qsTr("启动服务")
                            highlighted: true
                            enabled: !service.stopping
                            onClicked: {
                                if (service.running)
                                    service.stop();
                                else
                                    service.start(https.checked, address.currentText, Number(port.text), folder.text, user.text, pass.text);
                            }
                        }
                        Button {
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
                            model: service.routes
                            RowLayout {
                                required property var modelData
                                Layout.fillWidth: true
                                Label {
                                    Layout.preferredWidth: 116
                                    text: modelData.name || qsTr("默认目录")
                                    elide: Text.ElideRight
                                }
                                TextField {
                                    Layout.fillWidth: true
                                    readOnly: true
                                    selectByMouse: true
                                    text: modelData.url
                                    Accessible.name: qsTr("连接地址")
                                }
                                GlyphButton {
                                    enabled: service.running && !service.stopping
                                    glyph: "\uE8C8"
                                    label: qsTr("复制连接地址")
                                    onClicked: systemUi.copy(modelData.url)
                                }
                                GlyphButton {
                                    enabled: !service.stopping
                                    glyph: modelData.name ? "\uE711" : "\uE710"
                                    label: modelData.name ? qsTr("移除目录") : qsTr("添加目录")
                                    onClicked: {
                                        if (!modelData.name) {
                                            addRow.visible = true;
                                            name.forceActiveFocus();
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
                            TextField {
                                id: name
                                Layout.fillWidth: true
                                placeholderText: qsTr("请输入目录名")
                                onAccepted: add.clicked()
                            }
                            GlyphButton {
                                label: qsTr("取消")
                                glyph: "\uE711"
                                onClicked: {
                                    name.clear();
                                    addRow.visible = false;
                                }
                            }
                            GlyphButton {
                                id: add
                                label: qsTr("确认添加")
                                glyph: "\uE73E"
                                onClicked: {
                                    if (service.directory(name.text, true)) {
                                        name.clear();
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
    FluentDialog {
        id: remove
        property string name
        title: qsTr("移除连接地址？")
        parent: Overlay.overlay
        anchors.centerIn: parent
        modal: true
        standardButtons: Dialog.Ok | Dialog.Cancel
        Label {
            text: remove.name
        }
        onAccepted: service.directory(name, false)
    }
}
