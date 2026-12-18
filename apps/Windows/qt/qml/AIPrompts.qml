// 空对话提供常用提问。这里只发出预设文本，读取或移动收藏仍需按对话流程确认。
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

RowLayout {
    id: prompts
    // 通过预设身份保留整理意图，不依赖本地化后的提问文本。
    signal ask(var preset)
    spacing: 10
    readonly property color ink: palette.window.hslLightness < 0.5 ? "#86dac7" : palette.accent
    Repeater {
        model: [
            {id: "organize", label: qsTr("整理收藏"), icon: "",
             question: qsTr("帮我按主题整理收藏，建议合适的文件夹，并说明分类理由。")},
            {id: "summary", label: qsTr("提炼要点"), icon: "\uE8FD",
             question: qsTr("请逐篇提炼我收藏的文章要点，最后总结共同结论。")},
            {id: "compare", label: qsTr("对比观点"), icon: "\uE8AB",
             question: qsTr("对比我收藏的文章，列出观点的异同和各自的依据。")},
            {id: "order", label: qsTr("推荐阅读顺序"), icon: "\uE8F1",
             question: qsTr("请根据我收藏的文章，从入门到深入推荐阅读顺序，并说明理由。")}
        ]
        Button {
            id: option
            required property var modelData
            objectName: "aiPreset-" + modelData.id
            text: modelData.label
            Accessible.description: modelData.question
            ToolTip.visible: hovered
            ToolTip.delay: 600
            ToolTip.text: modelData.question
            implicitHeight: 40
            implicitWidth: contentItem.implicitWidth + 28
            leftPadding: 14; rightPadding: 14; topPadding: 0; bottomPadding: 0
            leftInset: 0; rightInset: 0; topInset: 0; bottomInset: 0
            contentItem: RowLayout {
                spacing: 8
                FolderIcon {
                    visible: !option.modelData.icon
                    Layout.preferredHeight: 16
                    Layout.preferredWidth: 16
                    ink: prompts.ink
                }
                UiGlyph { visible: !!option.modelData.icon; text: option.modelData.icon; color: prompts.ink }
                Label { text: option.text; font.pixelSize: 14 }
            }
            background: Rectangle {
                radius: 12
                color: Qt.alpha(prompts.ink, option.down ? 0.12 : option.hovered ? 0.06 : 0.015)
                border.color: option.hovered ? Qt.alpha(prompts.ink, 0.44) : Qt.alpha(palette.text, 0.14)
            }
            onClicked: prompts.ask(modelData)
        }
    }
}
