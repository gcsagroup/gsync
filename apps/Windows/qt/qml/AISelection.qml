// 对话中只展示少量带计数的本地筛选条件。点击条件不读取网页，最终确认才提交对应的修订。
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import "BookmarkFilters.js" as Filters

ColumnLayout {
    id: chooser
    objectName: "aiScopeChoices"
    required property var request
    required property string host
    signal confirm(var choice)
    spacing: 9
    readonly property var rows: request?.rows || []
    readonly property var options: request?.options || []
    property int activeIndex: -1
    property bool custom: false
    readonly property var choice: custom
        ? {scope: "selection", folder: "", label: keyword.text.trim(), items: Filters.matching(rows, keyword.text)}
        : options[activeIndex] || null
    readonly property int count: choice ? choice.items.length : 0
    readonly property int cachedCount: choice ? choice.items.filter(row => row.cached).length : 0
    // 更换范围后恢复默认复用，避免将前一次重读意图扩大到更多网站。
    onChoiceChanged: refresh.checked = false
    readonly property color ink: palette.window.hslLightness < 0.5 ? "#86dac7" : palette.accent

    Component.onCompleted: {
        // 有明确匹配才推荐第一项；零匹配或范围不明时由用户决定，不默认发送全库。
        if (options[0]?.kind === "topic") activeIndex = 0
    }
    function send() {
        if (vault.busy || !count) return
        const revisions = {}
        for (const row of choice.items) revisions[row.id] = row.revision
        confirm({scope: choice.scope, folder: choice.folder, revisions: revisions, count: count,
                 refresh: cachedCount > 0 && refresh.checked,
                 label: qsTr("%1 · %2 篇").arg(choice.label).arg(count)})
    }

    Flow {
        Layout.fillWidth: true
        Layout.preferredHeight: implicitHeight
        spacing: 8
        visible: chooser.rows.length > 0 && !chooser.custom
        Repeater {
            model: chooser.options
            Button {
                id: option
                required property int index
                required property var modelData
                objectName: "aiFilter-" + modelData.kind + "-" + index
                readonly property bool selected: chooser.activeIndex === index
                height: 36
                width: Math.min(218, face.implicitWidth + 24)
                text: qsTr("%1 · %2 篇").arg(modelData.label).arg(modelData.items.length)
                Accessible.name: text
                Accessible.selected: selected
                ToolTip.visible: hovered && title.truncated
                ToolTip.text: text
                onClicked: chooser.activeIndex = index
                background: Rectangle {
                    radius: 10
                    color: option.selected ? Qt.alpha(chooser.ink, 0.10)
                         : Qt.alpha(palette.text, option.hovered ? 0.06 : 0.018)
                    border.color: option.selected ? Qt.alpha(chooser.ink, 0.55) : Qt.alpha(palette.text, 0.14)
                }
                horizontalPadding: 12
                verticalPadding: 0
                contentItem: RowLayout {
                    id: face
                    spacing: 7
                    FolderIcon {
                        visible: !option.selected && option.modelData.kind === "folder"
                        Layout.preferredWidth: 16
                        Layout.preferredHeight: 16
                    }
                    UiGlyph {
                        visible: option.selected || option.modelData.kind !== "folder"
                        color: option.selected ? chooser.ink : palette.text
                        font.pixelSize: 14
                        text: option.selected ? "\uE73E"
                            : option.modelData.kind === "site" ? "\uE774" : option.modelData.kind === "topic" ? "\uE721" : "\uE734"
                    }
                    Label {
                        id: title
                        Layout.fillWidth: true
                        textFormat: Text.PlainText
                        text: option.modelData.label
                        elide: Text.ElideMiddle
                        color: option.selected ? chooser.ink : palette.text
                        font.weight: option.selected ? Font.DemiBold : Font.Normal
                    }
                    Label {
                        color: option.selected ? chooser.ink : Qt.alpha(palette.text, 0.65)
                        text: qsTr("%1 篇").arg(option.modelData.items.length)
                    }
                }
            }
        }
        DialogAction {
            objectName: "aiCustomFilter"
            actionIcon: 0xE721
            flat: true
            text: qsTr("自定义")
            horizontalPadding: 8
            onClicked: { chooser.custom = true; keyword.forceActiveFocus() }
        }
    }
    RowLayout {
        Layout.fillWidth: true
        visible: chooser.custom
        FormField {
            id: keyword
            objectName: "aiKeyword"
            Layout.fillWidth: true
            implicitHeight: UiSize.Compact
            placeholderText: qsTr("输入标题关键词、网站或文件夹名")
            Accessible.name: placeholderText
            maximumLength: 128
            Keys.onEscapePressed: chooser.custom = false
        }
        ActionButton {
            objectName: "aiBackToFilters"
            compact: true
            flat: true
            text: qsTr("返回")
            onClicked: chooser.custom = false
        }
    }
    RowLayout {
        Layout.fillWidth: true
        visible: chooser.rows.length > 0
        spacing: 10
        CheckBox {
            id: refresh
            objectName: "aiRefreshCached"
            visible: chooser.cachedCount > 0
            text: qsTr("重新读取已缓存的 %1 篇").arg(chooser.cachedCount)
            font.pixelSize: 13
        }
        Label {
            Layout.fillWidth: true
            textFormat: Text.PlainText
            wrapMode: Text.WrapAnywhere
            color: Qt.alpha(palette.text, 0.64)
            font.pixelSize: 12
            text: chooser.custom && keyword.text.trim() && !chooser.count ? qsTr("没有匹配的收藏")
                : chooser.cachedCount > 0 && !refresh.checked
                    ? (chooser.cachedCount === chooser.count
                        ? qsTr("将向 %1 发送摘要和必要引文。")
                        : qsTr("将向 %1 发送新读正文、候选目录名及已有摘要和必要引文。")).arg(chooser.host)
                : qsTr("阅读时将向 %1 发送网页正文和候选目录名称。").arg(chooser.host)
        }
        ActionButton {
            objectName: "aiReadSelection"
            compact: true
            enabled: !vault.busy && chooser.count > 0
            highlighted: true
            text: chooser.count ? qsTr("阅读 %1 篇").arg(chooser.count) : qsTr("开始阅读")
            onClicked: chooser.send()
        }
    }
}
