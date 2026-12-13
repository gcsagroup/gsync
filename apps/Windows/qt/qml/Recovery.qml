// 受保护的独立窗口显示恢复密钥。文本本身不提供系统复制菜单。
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Pane {
    font.family: "Microsoft YaHei UI"
    padding: 24
    palette.accent: "#007665"
    ColumnLayout {
        anchors.fill: parent
        spacing: 12
        Label {
            text: qsTr("恢复密钥")
            font.pixelSize: 21
            font.weight: Font.DemiBold
        }
        Label {
            text: qsTr("请将恢复密钥保存在安全的位置。")
        }
        Surface {
            Layout.fillWidth: true
            implicitHeight: 58
            Label {
                anchors.fill: parent
                anchors.margins: 12
                text: recoveryView.secret
                textFormat: Text.PlainText
                wrapMode: Text.WrapAnywhere
                verticalAlignment: Text.AlignVCenter
            }
        }
        Label {
            id: status
            Layout.fillWidth: true
            elide: Text.ElideMiddle
            textFormat: Text.PlainText
        }
        RowLayout {
            Layout.alignment: Qt.AlignRight
            ActionButton {
                actionIcon: ActionButton.CopyIcon
                text: qsTr("复制密钥")
                onClicked: status.text = recoveryView.copyKey() ? qsTr("已复制") : qsTr("复制失败，请重试")
            }
            ActionButton {
                actionIcon: ActionButton.SaveIcon
                text: qsTr("保存到文件")
                onClicked: status.text = recoveryView.saveKey()
            }
            ActionButton {
                actionIcon: ActionButton.ConfirmIcon
                text: qsTr("我已保存")
                highlighted: true
                onClicked: recoveryView.close()
            }
        }
    }
}
