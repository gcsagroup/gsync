// 所有可编辑密码使用同一个眼睛。失活只收起明文，当前输入与窗口状态保留。
import QtQuick
import QtQuick.Controls

FormField {
    id: field
    property bool revealed: false
    property bool generatorEnabled: false
    signal generateRequested
    rightPadding: generatorEnabled ? 76 : 40
    placeholderText: qsTr("请输入密码")
    echoMode: revealed ? TextInput.Normal : TextInput.Password
    inputMethodHints: Qt.ImhNoPredictiveText | Qt.ImhSensitiveData
    onTextChanged: if (!text)
        revealed = false
    Connections {
        target: field.Window.window
        function onActiveChanged() {
            if (!field.Window.window.active)
                field.revealed = false;
        }
    }
    Row {
        anchors.right: parent.right
        anchors.rightMargin: 3
        anchors.verticalCenter: parent.verticalCenter
        GlyphButton {
            objectName: field.objectName + "Eye"
            label: field.revealed ? qsTr("隐藏密码") : qsTr("显示密码")
            glyph: field.revealed ? "\uED1A" : "\uE7B3"
            onClicked: field.revealed = !field.revealed && field.length > 0
        }
        GlyphButton {
            objectName: field.objectName + "Generator"
            visible: field.generatorEnabled
            artwork: "qrc:/icons/dice.svg"
            label: qsTr("密码生成器")
            onClicked: field.generateRequested()
        }
    }
}
