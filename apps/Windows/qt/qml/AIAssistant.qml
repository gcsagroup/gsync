// 每次解锁共用一条消息流。输入框负责撰写与切换模型，收藏筛选只在对应的回复下方出现。
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Item {
    id: page
    required property string folder
    required property string selectedBookmark
    signal locate(string id)
    readonly property color ink: palette.window.hslLightness < 0.5 ? "#86dac7" : palette.accent
    readonly property color muted: Qt.alpha(palette.text, 0.64)
    readonly property bool tooLong: prompt.text.trim().length > 4000
    readonly property int lineWidth: Math.min(800, width - 64)

    property var presetAfterSetup: null
    // 快捷提问直接发送固定内容，绝不拼入或清空用户正在编辑的草稿。
    function submit(preset) {
        const question = preset ? preset.question : prompt.text.trim()
        if (vault.busy || chat.running || (!preset && tooLong) || !question) return
        if (!chat.modelName) {
            presetAfterSetup = preset
            settings.begin()
            return
        }
        if (!preset) prompt.clear()
        chat.send(question, preset?.id || "")
    }
    AIConversation {
        id: chat
        directory: page.folder
        selectedBookmark: page.selectedBookmark
        onRestoreDraft: text => prompt.text = text
        onApplied: review.close()
        onRunningChanged: if (!running && page.visible) prompt.forceActiveFocus()
    }
    AISettingsDialog {
        id: settings
        onRejected: page.presetAfterSetup = null
        onSaved: {
            modelSwitch.reset()
            chat.refreshModel()
            const preset = page.presetAfterSetup
            page.presetAfterSetup = null
            if (preset && chat.modelName) page.submit(preset)
        }
    }
    AIReviewDialog {
        id: review
        report: chat.report
        onLocate: id => page.locate(id)
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 20
        spacing: 0
        RowLayout {
            Layout.fillWidth: true
            Layout.minimumHeight: 48
            Layout.bottomMargin: 10
            spacing: 12
            Label {
                Layout.fillWidth: true
                text: qsTr("AI 助手")
                font.pixelSize: 24
                font.bold: true
            }
            GlyphButton {
                objectName: "configureAI"
                glyph: "\uE713"
                glyphSize: 18
                label: qsTr("模型设置")
                ToolTip.visible: hovered
                ToolTip.text: label
                enabled: !vault.busy && !chat.running
                onClicked: settings.begin()
            }
        }
        Rectangle { Layout.fillWidth: true; implicitHeight: 1; color: Qt.alpha(palette.text, 0.08) }
        Item {
            Layout.fillWidth: true
            Layout.fillHeight: true
            // 留白放在滚动区之外，长对话滚到底时首行也不会贴着标题分隔线。
            Layout.topMargin: 20
            Layout.bottomMargin: 20
            ColumnLayout {
                anchors.centerIn: parent
                visible: !chat.messages.count
                spacing: 16
                Rectangle {
                    Layout.alignment: Qt.AlignHCenter
                    implicitWidth: 56
                    implicitHeight: 56
                    radius: 19
                    color: Qt.alpha(page.ink, 0.095)
                    UiSymbolImage {
                        anchors.centerIn: parent
                        width: 32
                        height: 32
                        sourceSize: Qt.size(width, height)
                        color: page.ink
                        source: "qrc:/icons/ai-spark.svg"
                    }
                }
                Label {
                    Layout.alignment: Qt.AlignHCenter
                    font.pixelSize: 22
                    font.weight: Font.DemiBold
                    text: qsTr("有什么可以帮你？")
                }
                AIPrompts {
                    Layout.alignment: Qt.AlignHCenter
                    Layout.topMargin: 8
                    enabled: !vault.busy && !chat.running
                    onAsk: preset => page.submit(preset)
                }
            }
            ListView {
                id: thread
                objectName: "aiMessages"
                visible: chat.messages.count > 0
                // ListView 会重设委托的横坐标，直接将整列与输入框对齐。
                width: page.lineWidth
                anchors.horizontalCenter: parent.horizontalCenter
                anchors.top: parent.top
                anchors.bottom: parent.bottom
                clip: true
                boundsBehavior: Flickable.StopAtBounds
                spacing: 22
                model: chat.messages
                ScrollBar.vertical: ScrollBar {
                    parent: thread.parent
                    anchors.right: parent.right
                    height: thread.height
                }
                function revealLatest() {
                    forceLayout()
                    positionViewAtEnd()
                    // 长回复先展示第一行。短回复和选取范围仍跟随底部，避免把操作按钮挤出视口。
                    const latest = itemAtIndex(count - 1) as AIMessage
                    if (latest && !latest.outgoing && !chat.selectionRequest && latest.height > height)
                        positionViewAtIndex(count - 1, ListView.Beginning)
                }
                onCountChanged: Qt.callLater(revealLatest)
                onHeightChanged: if (chat.selectionRequest || atYEnd) Qt.callLater(revealLatest)
                delegate: AIMessage {
                    required property int index
                    property bool revealAfterResize: false
                    property bool awaitingBody: false
                    Component.onCompleted: awaitingBody = role === "report" && !body
                    width: thread.width
                    ink: page.ink
                    canReview: role === "report" && !!body && index === chat.reportIndex
                    onReviewRequested: { vault.clearError(); review.open() }
                    onToggleActivity: {
                        revealAfterResize = !expanded
                        chat.messages.setProperty(index, "expanded", !expanded)
                    }
                    // 阅读记录补上正文后消息数量不变，须等布局变高才可定位。滚回历史时重建的
                    // 委托已有正文，不应再次抢走滚动位置。
                    onHeightChanged: {
                        if (awaitingBody && body) {
                            awaitingBody = false
                            Qt.callLater(thread.revealLatest)
                        } else if (revealAfterResize) Qt.callLater(revealActivity)
                    }
                    function revealActivity() {
                        if (!revealAfterResize) return
                        revealAfterResize = false
                        thread.forceLayout()
                        thread.positionViewAtIndex(index, height > thread.height ? ListView.Beginning : ListView.Contain)
                    }
                }
                // 模型请求资料后才在本轮答复下方给出本地筛选条件，改问其他问题时释放筛选快照。
                footer: Item {
                    width: thread.width
                    height: selection.active ? selection.height + selection.y
                          : chat.running ? progress.height + progress.y : 0
                    onHeightChanged: Qt.callLater(thread.revealLatest)
                    Loader {
                        id: selection
                        active: !!chat.selectionRequest
                        y: 14
                        width: thread.width
                        sourceComponent: AISelection {
                            request: chat.selectionRequest
                            host: chat.host
                            onConfirm: choice => chat.read(choice)
                        }
                    }
                    // 思考、阅读和整理共用一行，图标按正文字号定宽，不随主题的默认进度控件放大。
                    Row {
                        id: progress
                        visible: chat.running
                        y: 20
                        spacing: 7
                        UiSpinner {
                            objectName: "aiProgressSpinner"
                            anchors.verticalCenter: parent.verticalCenter
                            width: UiGlyph.Action
                            color: page.ink
                        }
                        Label {
                            objectName: "aiProgressLabel"
                            anchors.verticalCenter: parent.verticalCenter
                            font.pixelSize: 14
                            color: page.muted
                            text: chat.pending?.stage === "read"
                                ? qsTr("正在阅读收藏  %1 / %2").arg(Math.max(0, vault.exportProgress)).arg(chat.pending.total)
                                : chat.pending?.stage === "answer" ? qsTr("正在整理回答…") : qsTr("正在思考…")
                        }
                    }
                }
            }
            // 只淡出被裁剪的消息，定位到长回复的开头时须完整显示第一行。
            Rectangle {
                anchors.top: thread.top
                anchors.left: thread.left
                width: thread.width
                height: 12
                visible: !thread.atYBeginning && thread.indexAt(1, thread.contentY - 1) >= 0
                gradient: Gradient {
                    GradientStop { position: 0.35; color: page.palette.base }
                    GradientStop { position: 1; color: Qt.alpha(page.palette.base, 0) }
                }
            }
        }
        Label {
            Layout.alignment: Qt.AlignHCenter
            Layout.preferredWidth: page.lineWidth
            Layout.bottomMargin: 8
            visible: !!text && !settings.visible && !review.visible
            textFormat: Text.PlainText
            wrapMode: Text.Wrap
            color: palette.window.hslLightness < 0.5 ? "#ffa297" : "#b23d31"
            text: page.tooLong ? qsTr("问题最多可输入 4000 个字符") : vault.error
        }
        Rectangle {
            id: composer
            objectName: "aiComposer"
            Layout.alignment: Qt.AlignHCenter
            Layout.preferredWidth: page.lineWidth
            // 输入区按行增长，模型与发送操作固定在下方，长问题仅滚动正文。
            implicitHeight: 70 + Math.max(26, Math.min(96, prompt.contentHeight))
            radius: 18
            color: Qt.alpha(palette.text, 0.014)
            border.color: prompt.activeFocus ? Qt.alpha(page.ink, 0.56) : Qt.alpha(palette.text, 0.18)
            ScrollView {
                anchors.fill: parent
                anchors.leftMargin: 18
                anchors.rightMargin: 18
                anchors.topMargin: 14
                anchors.bottomMargin: 56
                clip: true
                TextArea {
                    id: prompt
                    objectName: "aiPrompt"
                    background: null
                    leftPadding: 0; rightPadding: 0; topPadding: 0; bottomPadding: 0
                    verticalAlignment: TextEdit.AlignTop
                    font.pixelSize: 16
                    textFormat: TextEdit.PlainText
                    wrapMode: TextEdit.Wrap
                    readOnly: chat.running
                    placeholderText: qsTr("输入消息…")
                    placeholderTextColor: Qt.alpha(palette.text, 0.52)
                    Accessible.name: qsTr("向 AI 助手提问")
                    Accessible.description: qsTr("Enter 发送，Shift + Enter 换行")
                    Keys.onPressed: event => {
                        if (inputMethodComposing) return
                        if (event.key === Qt.Key_Escape && chat.selectionRequest) {
                            chat.selectionRequest = null
                            event.accepted = true
                        } else if ((event.key === Qt.Key_Return || event.key === Qt.Key_Enter)
                                   && !(event.modifiers & Qt.ShiftModifier)) {
                            event.accepted = true
                            page.submit()
                        }
                    }
                }
            }
            AIModelSwitch {
                id: modelSwitch
                anchors.left: parent.left
                anchors.leftMargin: 9
                anchors.verticalCenter: send.verticalCenter
                width: Math.min(implicitWidth, parent.width - 80, 360)
                modelName: chat.modelName
                onConfigure: settings.begin()
                onSelected: name => {
                    chat.switchModel(name)
                    prompt.forceActiveFocus()
                }
            }
            Button {
                id: send
                objectName: "aiSend"
                anchors.right: parent.right
                anchors.bottom: parent.bottom
                anchors.margins: 10
                width: 38
                height: 38
                text: chat.running ? qsTr("停止") : qsTr("发送")
                Accessible.name: text
                ToolTip.visible: hovered
                ToolTip.text: text
                enabled: chat.running || (!vault.busy && !page.tooLong && !!prompt.text.trim())
                onClicked: chat.running ? vault.cancelAI() : page.submit()
                background: Rectangle {
                    radius: height / 2
                    color: !send.enabled ? Qt.alpha(page.ink, 0.10)
                         : send.down ? Qt.darker(palette.accent, 1.24)
                         : send.hovered ? Qt.darker(palette.accent, 1.10) : palette.accent
                }
                contentItem: Item {
                    UiSymbolImage {
                        visible: !chat.running
                        anchors.centerIn: parent
                        source: "qrc:/icons/ai-send.svg"
                        color: send.enabled ? "white" : Qt.alpha(page.ink, 0.68)
                    }
                    Rectangle {
                        visible: chat.running
                        anchors.centerIn: parent
                        width: 14
                        height: 14
                        radius: 3
                        color: "white"
                    }
                }
            }
        }
    }
}
