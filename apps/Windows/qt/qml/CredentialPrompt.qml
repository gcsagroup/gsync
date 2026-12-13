// 站点授权用独立模态窗口。默认焦点在说明，关闭或 Esc 均不授权。
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

DialogPage {
    id: prompt
    required property string browser
    required property string origin
    property bool approved: false
    width: 448
    height: implicitHeight
    focus: true
    contentItem: ColumnLayout {
        spacing: 12
        Label {
            Layout.fillWidth: true
            textFormat: Text.PlainText
            wrapMode: Text.Wrap
            text: qsTr("允许 %1 在本次解锁期间访问此网站的账号？").arg(prompt.browser)
        }
        Label {
            Layout.fillWidth: true
            text: prompt.origin
            textFormat: Text.PlainText
            wrapMode: Text.WrapAnywhere
            font.weight: Font.DemiBold
        }
        DialogAction {
            objectName: "allowWebsite"
            Layout.alignment: Qt.AlignRight
            actionIcon: ActionButton.ConfirmIcon
            text: qsTr("允许访问")
            highlighted: true
            onClicked: {
                prompt.approved = true;
                prompt.Window.window.close();
            }
        }
    }
}
