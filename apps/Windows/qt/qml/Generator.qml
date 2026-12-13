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
    width: Math.min(480, parent.width - 32)
    closePolicy: Popup.CloseOnEscape
    function make() {
        candidate = systemUi.password(Math.round(lengthSlider.value), groups);
        copied = false;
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
        Surface {
            Layout.fillWidth: true
            implicitHeight: 76
            RowLayout {
                anchors.fill: parent
                anchors.margins: 12
                Label {
                    Layout.fillWidth: true
                    objectName: "generatorPreview"
                    text: dialog.candidate
                    textFormat: Text.PlainText
                    font.pixelSize: 18
                    font.weight: Font.DemiBold
                    wrapMode: Text.WrapAnywhere
                }
                GlyphButton {
                    glyph: "\uE72C"
                    label: qsTr("重新生成")
                    onClicked: dialog.make()
                }
                GlyphButton {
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
        Label {
            id: feedback
            visible: text.length > 0
            color: palette.brightText
        }
        RowLayout {
            Layout.alignment: Qt.AlignRight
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
