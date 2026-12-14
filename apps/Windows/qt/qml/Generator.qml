// 独立入口只复制。编辑入口确认时才把候选交回草稿，关闭或锁定时释放预览。
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

FluentDialog {
    id: dialog
    objectName: "generatorDialog"
    property bool editing: false
    property string candidate
    property bool copied: false
    property int groups: 15
    signal usePassword(string value)
    title: qsTr("密码生成器")
    modal: true
    anchors.centerIn: parent
    width: Math.min(500, parent.width - 32)
    closePolicy: Popup.CloseOnEscape
    function make() {
        candidate = systemUi.password(Math.round(lengthSlider.value), groups);
        copied = false;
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
        copied = systemUi.copy(candidate);
        feedback.text = copied ? "" : qsTr("复制失败，请重试");
    }
    onClosed: {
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
                    objectName: "regeneratePassword"
                    glyph: "\uE72C"
                    label: qsTr("重新生成")
                    onClicked: dialog.make()
                }
                GlyphButton {
                    objectName: "copyGeneratedPassword"
                    visible: dialog.editing
                    glyph: dialog.copied ? "\uE73E" : "\uE8C8"
                    label: qsTr("复制密码")
                    onClicked: dialog.copyValue()
                }
            }
        }
        RowLayout {
            Layout.fillWidth: true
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
            Label {
                text: qsTr("字符")
                Layout.preferredWidth: 48
            }
            Repeater {
                model: ["a–z", "A–Z", "0–9", "@#%"]
                ActionButton {
                    required property int index
                    required property string modelData
                    Layout.fillWidth: true
                    text: modelData
                    highlighted: (dialog.groups & (1 << index)) !== 0
                    onClicked: {
                        let next = dialog.groups ^ (1 << index);
                        if (next) {
                            dialog.groups = next;
                            dialog.make();
                        }
                    }
                }
            }
        }
        RowLayout {
            Layout.fillWidth: true
            Label {
                id: feedback
                Layout.fillWidth: true
                color: palette.window.hslLightness < 0.5 ? "#ffaaa1" : "#ad342a"
            }
            DialogAction {
                objectName: "useGeneratedPassword"
                enabled: !!dialog.candidate
                highlighted: true
                actionIcon: dialog.editing || dialog.copied ? ActionButton.ConfirmIcon : ActionButton.CopyIcon
                text: dialog.editing ? qsTr("确认使用") : dialog.copied ? qsTr("已复制") : qsTr("复制密码")
                onClicked: {
                    if (dialog.editing) {
                        dialog.usePassword(dialog.candidate);
                        dialog.close();
                    } else
                        dialog.copyValue();
                }
            }
        }
    }
}
