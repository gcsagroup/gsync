// 独立入口只复制。编辑入口确认时才把候选交回草稿，关闭或锁定时释放预览。
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

FluentDialog {
    id: dialog
    objectName: "generatorDialog"
    property bool editing: false
    property string candidate
    property int groups: 15
    readonly property bool dark: palette.window.hslLightness < 0.5
    readonly property color actionInk: dark ? "#86dac7" : "#00695b"
    signal usePassword(string value)
    title: qsTr("密码生成器")
    modal: true
    anchors.centerIn: parent
    width: Math.min(500, parent.width - 32)
    closePolicy: Popup.CloseOnEscape
    function make() {
        candidate = systemUi.password(Math.round(lengthSlider.value), groups);
        copied.stop();
        feedback.text = "";
    }
    function begin(inEditor) {
        editing = inEditor;
        groups = 15;
        lengthSlider.value = 24;
        make();
        open();
    }
    function copyValue() {
        if (systemUi.copy(candidate)) {
            feedback.text = "";
            copied.restart();
        } else {
            copied.stop();
            feedback.text = qsTr("复制失败，请重试");
        }
    }
    // 复制只短暂切换图标，不改变按钮宽度，也不将候选密码写回编辑框。
    Timer { id: copied; interval: 1600 }
    onClosed: {
        copied.stop();
        candidate = "";
        feedback.text = "";
        editing = false;
    }
    contentItem: ColumnLayout {
        spacing: 14
        Rectangle {
            objectName: "generatorPanel"
            Layout.fillWidth: true
            implicitHeight: 84
            radius: 10
            color: Qt.tint(palette.base, Qt.alpha(palette.accent, 0.07))
            RowLayout {
                anchors.fill: parent
                anchors.margins: 12
                spacing: 4
                Label {
                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                    Layout.fillHeight: true
                    Layout.rightMargin: 6
                    objectName: "generatorPreview"
                    // 只在预览层平分长密码。复制和填入草稿始终使用原始候选，不能带入换行。
                    text: {
                        const value = dialog.candidate;
                        if (value.length <= 32)
                            return value;
                        const middle = Math.ceil(value.length / 2);
                        return value.slice(0, middle) + "\n" + value.slice(middle);
                    }
                    textFormat: Text.PlainText
                    font.family: "Consolas"
                    font.pixelSize: 18
                    font.letterSpacing: 0.4
                    fontSizeMode: Text.HorizontalFit
                    minimumPixelSize: 14
                    lineHeight: 1.18
                    horizontalAlignment: Text.AlignHCenter
                    verticalAlignment: Text.AlignVCenter
                }
                GlyphButton {
                    id: refresh
                    objectName: "regeneratePassword"
                    glyph: "\uE72C"
                    label: qsTr("重新生成")
                    palette.buttonText: dialog.actionInk
                    background: Rectangle {
                        radius: height / 2
                        color: refresh.down ? Qt.alpha(dialog.actionInk, 0.18)
                             : refresh.hovered ? Qt.alpha(dialog.actionInk, 0.1) : dialog.palette.base
                    }
                    onClicked: dialog.make()
                }
            }
        }
        RowLayout {
            Layout.fillWidth: true
            spacing: 8
            Label {
                text: qsTr("长度")
                Layout.preferredWidth: 48
            }
            Slider {
                id: lengthSlider
                objectName: "lengthSlider"
                Layout.fillWidth: true
                from: 8
                to: 64
                value: 24
                stepSize: 1
                snapMode: Slider.SnapAlways
                Accessible.name: qsTr("密码长度")
                onValueChanged: if (dialog.visible)
                    dialog.make()
                background: Rectangle {
                    x: lengthSlider.leftPadding
                    y: lengthSlider.topPadding + (lengthSlider.availableHeight - height) / 2
                    width: lengthSlider.availableWidth
                    height: 4
                    radius: 2
                    color: Qt.alpha(lengthSlider.palette.text, 0.16)
                    Rectangle {
                        width: parent.width * lengthSlider.visualPosition
                        height: parent.height
                        radius: 2
                        color: lengthSlider.palette.accent
                    }
                }
                handle: Rectangle {
                    x: lengthSlider.leftPadding + lengthSlider.visualPosition * (lengthSlider.availableWidth - width)
                    y: lengthSlider.topPadding + (lengthSlider.availableHeight - height) / 2
                    implicitWidth: 16
                    implicitHeight: 16
                    radius: 8
                    color: lengthSlider.palette.accent
                }
            }
            Label {
                text: Math.round(lengthSlider.value) + qsTr(" 位")
                Layout.preferredWidth: 44
                horizontalAlignment: Text.AlignRight
            }
        }
        RowLayout {
            spacing: 8
            Label {
                text: qsTr("字符")
                Layout.preferredWidth: 48
            }
            Repeater {
                model: ["a–z", "A–Z", "0–9", "@#%"]
                CheckBox {
                    id: option
                    required property int index
                    required property string modelData
                    readonly property int mask: 1 << index
                    objectName: "generatorGroup-" + index
                    Layout.fillWidth: true
                    Layout.preferredWidth: 88
                    implicitHeight: 34
                    // Fluent 的复选框分别设置四边留白，移除指示器后需要逐边清零才能居中。
                    leftPadding: 0
                    rightPadding: 0
                    topPadding: 0
                    bottomPadding: 0
                    topInset: 0
                    bottomInset: 0
                    text: modelData
                    checked: (dialog.groups & mask) !== 0
                    // 保留多选和读屏语义。仅用底色切换状态，最后一组不能取消或触发重新生成。
                    indicator: null
                    nextCheckState: () => !checked || dialog.groups === mask ? Qt.Checked : Qt.Unchecked
                    onClicked: {
                        const next = checked ? dialog.groups | mask : dialog.groups & ~mask;
                        if (next !== dialog.groups) {
                            dialog.groups = next;
                            dialog.make();
                        }
                    }
                    contentItem: Text {
                        text: option.text
                        color: option.checked ? "white" : dialog.dark ? "#e5edeb" : "#475b57"
                        font.pixelSize: 14
                        font.weight: Font.DemiBold
                        horizontalAlignment: Text.AlignHCenter
                        verticalAlignment: Text.AlignVCenter
                    }
                    background: Rectangle {
                        readonly property color fill: option.checked ? (dialog.dark ? "#10493f" : "#23473f")
                                                                    : (dialog.dark ? "#465451" : "#edf2f1")
                        radius: height / 2
                        color: option.down ? Qt.tint(fill, Qt.alpha("black", 0.12))
                             : option.hovered ? Qt.tint(fill, Qt.alpha(option.checked ? "white" : dialog.actionInk, 0.09))
                             : fill
                        border.width: dialog.dark && option.checked ? 1 : 0
                        border.color: dialog.actionInk
                    }
                }
            }
        }
        RowLayout {
            Layout.fillWidth: true
            Layout.topMargin: 4
            spacing: 10
            Label {
                id: feedback
                objectName: "generatorFeedback"
                Layout.fillWidth: true
                color: dialog.dark ? "#ffaaa1" : "#ad342a"
            }
            DialogAction {
                id: copyButton
                objectName: "copyGeneratedPassword"
                enabled: !!dialog.candidate
                horizontalPadding: 18
                font.weight: Font.DemiBold
                palette.buttonText: dialog.actionInk
                background: Rectangle {
                    radius: 8
                    color: Qt.alpha(dialog.actionInk, copyButton.down ? 0.18 : copyButton.hovered ? 0.12 : 0.065)
                    border.color: Qt.alpha(dialog.actionInk, copyButton.hovered ? 0.44 : 0.24)
                }
                actionIcon: copied.running ? ActionButton.ConfirmIcon : ActionButton.CopyIcon
                text: qsTr("复制密码")
                onClicked: dialog.copyValue()
            }
            DialogAction {
                objectName: "useGeneratedPassword"
                visible: dialog.editing
                enabled: !!dialog.candidate
                horizontalPadding: 18
                highlighted: true
                actionIcon: ActionButton.ConfirmIcon
                text: qsTr("确认")
                onClicked: {
                    dialog.usePassword(dialog.candidate);
                    dialog.close();
                }
            }
        }
    }
}
