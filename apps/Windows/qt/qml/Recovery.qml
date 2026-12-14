// 受保护的独立窗口显示恢复密钥。文本本身不提供系统复制菜单。
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

DialogPage {
    id: page
    width: 540
    height: implicitHeight
    bottomPadding: 24
    contentItem: ColumnLayout {
        spacing: 14
        Label {
            text: qsTr("请将恢复密钥保存在安全的位置。")
        }
        Rectangle {
            objectName: "recoveryKeyPanel"
            Layout.fillWidth: true
            implicitHeight: Math.max(60, keyText.implicitHeight + 24)
            radius: 10
            color: Qt.tint(palette.base, Qt.alpha(palette.accent, 0.07))
            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: 16
                anchors.rightMargin: 10
                spacing: 8
                Label {
                    id: keyText
                    objectName: "recoveryKeyText"
                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                    text: recoveryView.secret
                    textFormat: Text.PlainText
                    font.family: "Consolas"
                    font.pixelSize: 16
                    wrapMode: Text.WrapAnywhere
                }
                GlyphButton {
                    objectName: "copyRecoveryKey"
                    label: qsTr("复制恢复密钥")
                    glyph: copied.running ? "\uE73E" : "\uE8C8"
                    palette.buttonText: page.palette.window.hslLightness < 0.5 ? "#86dac7" : page.palette.accent
                    // 只切换图标，不把密钥或复制成功文案写入提示区。
                    Timer { id: copied; interval: 1600 }
                    function showCopyResult(ok) {
                        status.text = ok ? "" : qsTr("复制失败，请重试");
                        if (ok)
                            copied.restart();
                        else
                            copied.stop();
                    }
                    onClicked: showCopyResult(recoveryView.copyKey())
                }
            }
        }
        RowLayout {
            Layout.fillWidth: true
            Layout.topMargin: 4
            spacing: 12
            Label {
                id: status
                objectName: "recoveryError"
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                textFormat: Text.PlainText
                elide: Text.ElideRight
                color: palette.window.hslLightness < 0.5 ? "#ffaaa1" : "#ad342a"
            }
            DialogAction {
                objectName: "saveRecoveryKey"
                highlighted: true
                actionIcon: ActionButton.SaveIcon
                text: qsTr("保存到文件")
                onClicked: {
                    copied.stop();
                    status.text = recoveryView.saveKey();
                }
            }
        }
    }
}
