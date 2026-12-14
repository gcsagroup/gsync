// 解锁和新建共用位置行。选择操作留给宿主，行内只展示名称及可选中的完整路径。
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Rectangle {
    id: row
    objectName: "vaultLocation"
    required property string location
    required property bool remote
    required property bool creating
    required property bool busy
    signal choose()

    Layout.fillWidth: true
    implicitHeight: Math.max(UiSize.Form, details.implicitHeight) + 22
    radius: 10
    readonly property color accent: palette.window.hslLightness < 0.5 ? "#86dac7" : palette.accent
    color: Qt.tint(palette.base, Qt.alpha(accent, action.down ? 0.14 : action.hovered ? 0.095 : 0.052))

    // 按钮在路径下方。空位置整行可点，已有路径时拖选文字不会弹出选择器。
    AbstractButton {
        id: action
        objectName: row.creating ? "browseVault" : "changeVault"
        anchors.fill: parent
        visible: !row.remote || !row.creating
        enabled: !row.busy
        hoverEnabled: true
        text: row.remote ? qsTr("打开本地库") : row.location ? qsTr("更换") : qsTr("选择")
        Accessible.name: row.remote ? text : !row.creating ? qsTr("更换保险库")
                                                 : row.location ? qsTr("更换保存位置") : qsTr("选择保存位置")
        onClicked: row.choose()
        HoverHandler { cursorShape: Qt.PointingHandCursor }
    }
    RowLayout {
        anchors.fill: parent
        anchors.leftMargin: 14
        anchors.rightMargin: 16
        spacing: 12
        Image {
            Layout.preferredWidth: 36
            Layout.preferredHeight: 36
            source: row.remote ? "qrc:/icons/vault-cloud.svg" : "qrc:/icons/vault-open.svg"
            sourceSize: Qt.size(36 * Screen.devicePixelRatio, 36 * Screen.devicePixelRatio)
            Accessible.ignored: true
        }
        ColumnLayout {
            id: details
            Layout.fillWidth: true
            Layout.minimumWidth: 0
            spacing: 3
            Label {
                objectName: "vaultName"
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                text: row.remote ? qsTr("WebDAV") : row.location ? systemUi.fileName(row.location) : qsTr("保存位置")
                textFormat: Text.PlainText
                font.pixelSize: 16
                font.weight: Font.DemiBold
                elide: Text.ElideRight
            }
            PathField {
                objectName: row.creating ? "createPath" : "unlockPath"
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                plain: true
                location: row.location
                enabled: !!location
                placeholderText: qsTr("设置文件名和保存目录")
                placeholderTextColor: Qt.alpha(row.palette.text, 0.65)
                Accessible.name: row.remote ? qsTr("远端目录") : row.creating ? qsTr("保存位置") : qsTr("保险库路径")
            }
        }
        Row {
            objectName: "locationAction"
            visible: action.visible
            spacing: 6
            Label {
                id: caption
                text: action.text
                font.pixelSize: 14
                font.weight: Font.Medium
                color: action.enabled ? row.accent : row.palette.placeholderText
                Accessible.ignored: true
            }
            UiGlyph {
                anchors.verticalCenter: caption.verticalCenter
                text: "\uE76C"
                font.pixelSize: UiGlyph.Indicator
                color: caption.color
            }
        }
    }
}
