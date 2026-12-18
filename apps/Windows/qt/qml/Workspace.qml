// 侧栏和工具入口在所有已解锁页面保持一致。进入编辑时，切换选择前须先保存或取消草稿。
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

RowLayout {
    id: workspace
    required property var host
    property int page: 0
    property string bookmarkFolder: ""
    property string selectedBookmark: ""
    property bool assistantOpened: false
    property bool editing: panel.item && panel.item.editing === true
    readonly property color selectionInk: palette.window.hslLightness < 0.5 ? "#86dac7" : palette.accent
    signal generate
    spacing: 0
    // 导航直接放在窗口背景上，工具和主导航的图标、文字各自对齐。
    component SidebarButton: Button {
        id: control
        property string glyph
        property url artwork
        // 有字体字形时仅在选中后使用面图。同步的线框和面图均使用配套矢量资源。
        readonly property bool showArtwork: !!artwork.toString() && (!glyph || highlighted)
        property bool showSwitch: false
        property bool switchedOn: false
        Layout.fillWidth: true
        implicitHeight: UiSize.Form
        leftPadding: 12
        rightPadding: 8
        Accessible.name: text
        flat: true
        background: Rectangle {
            radius: 8
            color: control.down ? Qt.alpha(workspace.selectionInk, 0.08)
                 : control.hovered && !control.highlighted ? Qt.alpha(palette.text, 0.045) : "transparent"
        }
        contentItem: RowLayout {
            spacing: 8
            Item {
                Layout.preferredWidth: UiGlyph.Feature
                Layout.preferredHeight: UiGlyph.Feature
                UiGlyph {
                    anchors.centerIn: parent
                    visible: !control.showArtwork
                    text: control.glyph
                }
                UiSymbolImage {
                    objectName: control.objectName + "Artwork"
                    anchors.centerIn: parent
                    visible: control.showArtwork
                    source: control.artwork
                    color: !control.enabled ? palette.placeholderText
                         : control.highlighted ? workspace.selectionInk : palette.buttonText
                }
            }
            Label {
                objectName: control.objectName + "Label"
                Layout.fillWidth: true
                text: control.text
                elide: Text.ElideRight
                font.weight: control.highlighted ? Font.DemiBold : Font.Normal
            }
            // 开关仅反映系统确认后的状态，点整行仍由原来的验证流程处理。
            Rectangle {
                visible: control.showSwitch
                implicitWidth: 26
                implicitHeight: 15
                radius: 8
                color: control.switchedOn ? palette.accent : Qt.alpha(palette.text, 0.38)
                Rectangle {
                    x: control.switchedOn ? 13 : 2
                    y: 2
                    width: 11
                    height: 11
                    radius: 6
                    color: "white"
                }
            }
        }
    }
    Item {
        Layout.fillHeight: true
        Layout.preferredWidth: 204
        // 只移动选中底色和竖条。页面立即切换，旧页面的密码和编辑控件不参与动画。
        Rectangle {
            id: selection
            objectName: "navigationSelection"
            readonly property Item target: navigation.count > workspace.page ? navigation.itemAt(workspace.page) : null
            readonly property bool animate: workspace.host.visible && workspace.host.visibility !== Window.Minimized
                && (!Qt.MotionPreference || Qt.styleHints.accessibility?.motionPreference !== Qt.MotionPreference.ReducedMotion)
            x: sidebar.x
            y: sidebar.y + (target ? target.y : 0)
            width: sidebar.width
            height: target ? target.height : 0
            radius: 8
            color: Qt.alpha(workspace.selectionInk, 0.11)
            // 沿用原生版 180 毫秒二次缓出。再次点选从当前绘制位置改向，不排队播放。
            Behavior on y {
                enabled: selection.animate
                NumberAnimation {
                    id: slide
                    duration: 180
                    easing.type: Easing.OutQuad
                }
            }
            onAnimateChanged: if (!animate && slide.running) slide.complete()
            Rectangle {
                width: 3
                height: 18
                radius: 2
                anchors.verticalCenter: parent.verticalCenter
                color: workspace.selectionInk
            }
        }
        ColumnLayout {
            id: sidebar
            anchors.fill: parent
            anchors.margins: 12
            // 首项与页面标题居中对齐，末项与列表底部的回收站对齐。
            anchors.topMargin: 23
            anchors.bottomMargin: 30
            spacing: 5
            Repeater {
                id: navigation
                model: [qsTr("收藏夹"), qsTr("密码库"), qsTr("同步"), qsTr("AI 助手")]
                SidebarButton {
                    required property int index
                    required property string modelData
                    objectName: "nav" + index
                    enabled: !workspace.editing && !vault.busy
                    highlighted: workspace.page === index
                    text: modelData
                    glyph: ["\uE734", "\uE8D7", "", "\uE8F2"][index]
                    artwork: ["qrc:/icons/nav-star-filled.svg", "qrc:/icons/nav-key-filled.svg",
                              highlighted ? "qrc:/icons/nav-sync-filled.svg" : "qrc:/icons/nav-sync.svg",
                              "qrc:/icons/nav-chat-filled.svg"][index]
                    onClicked: {
                        // 只带入最近浏览位置供用户选择，不在切页时读取或发送网页。
                        if (workspace.page === 0 && panel.item) {
                            workspace.bookmarkFolder = panel.item.trash ? "" : panel.item.folder
                            workspace.selectedBookmark = panel.item.selectedBookmark
                        }
                        if (index === 3) workspace.assistantOpened = true
                        vault.clearError();
                        workspace.page = index;
                    }
                }
            }
            Item {
                Layout.fillHeight: true
            }
            SidebarButton {
                objectName: "workspaceGenerator"
                artwork: "qrc:/icons/dice.svg"
                text: qsTr("密码生成器")
                onClicked: workspace.generate()
            }
            SidebarButton {
                visible: !/^https?:/i.test(vault.location)
                objectName: "helloSettings"
                enabled: !vault.busy
                glyph: "\uE928"
                text: "Windows Hello"
                Accessible.name: vault.hello ? qsTr("关闭 Windows Hello") : qsTr("启用 Windows Hello")
                showSwitch: true
                switchedOn: vault.hello
                font.pixelSize: 13
                onClicked: {
                    if (vault.hello)
                        vault.disableWindowsHello();
                    else
                        helloPrompt.open();
                }
            }
        }
    }
    // 内容底板常驻，避免分隔线贯穿标题栏，切页时也不会重建窗口边界。
    Rectangle {
        objectName: "workspaceSurface"
        Layout.fillWidth: true
        Layout.fillHeight: true
        Layout.rightMargin: 12
        Layout.bottomMargin: 12
        radius: 14
        color: palette.base
        Loader {
            id: panel
            anchors.fill: parent
            sourceComponent: workspace.page === 0 ? bookmarks : workspace.page === 1 ? passwords
                             : workspace.page === 2 ? sync : null
        }
        // 切页保留本次解锁的对话。锁定销毁工作区，下一次解锁重新开始。
        Loader {
            anchors.fill: parent
            active: workspace.assistantOpened
            visible: workspace.page === 3
            sourceComponent: AIAssistant {
                folder: workspace.bookmarkFolder
                selectedBookmark: workspace.selectedBookmark
                onLocate: id => {
                    workspace.page = 0
                    panel.item.locateBookmark(id)
                }
            }
        }
    }
    Component {
        id: bookmarks
        BookmarkPage {}
    }
    Component {
        id: passwords
        PasswordLibrary {}
    }
    Component {
        id: sync
        SyncPage {
            host: workspace.host
        }
    }
    HelloDialog { id: helloPrompt }
}
