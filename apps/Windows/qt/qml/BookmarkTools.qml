// 网页工具只提交用户选中的网址，选择、进度和逐页结果在同一弹窗中切换。
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

FluentDialog {
    id: tools
    objectName: "bookmarkToolsDialog"
    modal: true
    // 目录下拉层独立于弹窗缩放。快速切到 AI 标签时也应从第一帧就对齐选择框。
    enter: Transition { NumberAnimation { property: "opacity"; from: 0; to: 1; duration: 83 } }
    exit: Transition { NumberAnimation { property: "opacity"; from: 1; to: 0; duration: 83 } }
    anchors.centerIn: parent
    width: Math.min(aiMode ? 754 : 624, parent.width - 40)
    // 按整批条目数确定高度，过滤或改变勾选时窗口位置保持稳定。
    height: Math.min(parent.height - 40, aiMode ? 526 : Math.min(546,
                     report ? 184 + (report.directory ? 65 : 0) + Math.max(1, report.rows.length) * 80
                            : 308 + Math.min(6, Math.max(2, pages.length)) * 54))
    title: aiMode && ai.report ? qsTr("整理结果") : !report ? qsTr("网页工具") : exporting ? qsTr("导出结果") : qsTr("检测结果")
    property var pages: []
    property var report: null
    property bool stopping: false
    property string currentFolder
    property string selectedBookmark
    property var folders: []
    property bool aiInitialized: false
    readonly property bool aiMode: operation === "ai"
    signal locateBookmark(string id)
    readonly property bool running: vault.exportProgress >= 0
    readonly property string operation: mode.currentItem?.operation || "check"
    readonly property bool exporting: operation !== "check"
    closeEnabled: !running && !ai.moving
    closePolicy: closeEnabled ? Popup.CloseOnEscape : Popup.NoAutoClose
    onAiModeChanged: if (aiMode && !aiInitialized && visible) {
        aiInitialized = true
        ai.begin(selectedBookmark, picker.selection)
    }

    function refreshPages() {
        pages = vault.bookmarkPages();
        picker.selection = new Set(pages.filter(p => picker.selection.has(p.url)).map(p => p.url));
    }
    function begin() {
        vault.clearError();
        mode.currentIndex = 0;
        picker.reset();
        refreshPages();
        open();
    }
    function start() {
        if (!runButton.enabled)
            return;
        const folder = exporting ? systemUi.chooseFolder("") : "";
        if (exporting && !folder)
            return;
        stopping = false;
        vault.exportBookmarks(folder, operation, Array.from(picker.selection));
    }
    onClosed: {
        ai.reset()
        aiInitialized = false
        pages = [];
        report = null;
        picker.reset();
        vault.clearError();
    }
    Connections {
        target: vault
        function onWebTaskFinished(results, directory, cancelled) {
            tools.report = {rows: results, directory: directory, cancelled: cancelled};
        }
        function onContentsChanged() {
            if (tools.visible && !tools.running && !tools.report)
                tools.refreshPages();
        }
        function onLocked() { tools.close(); }
    }
    // 每个标签直接携带后端任务名，切换标签沿用同一份筛选和勾选状态。
    component TaskTab: TabButton {
        id: tab
        implicitHeight: 34
        contentItem: Label {
            text: tab.text
            font.weight: tab.checked ? Font.DemiBold : Font.Normal
            color: tab.checked ? tab.palette.accent : tab.palette.text
            horizontalAlignment: Text.AlignHCenter
            verticalAlignment: Text.AlignVCenter
        }
        background: Rectangle {
            radius: 5
            color: tab.checked ? tab.palette.base : Qt.alpha(tab.palette.text, tab.hovered ? 0.05 : 0)
            border.color: Qt.alpha(tab.palette.text, tab.checked ? 0.13 : 0)
        }
        required property string operation
        objectName: "webToolTab-" + operation
    }
    contentItem: ColumnLayout {
        spacing: 12
        TabBar {
            id: mode
            padding: 3
            spacing: 3
            background: Rectangle { radius: 8; color: Qt.alpha(palette.text, 0.055) }
            Layout.fillWidth: true
            visible: !tools.report && !(tools.aiMode && ai.report)
            enabled: !vault.busy
            TaskTab { text: qsTr("检测网址"); operation: "check" }
            TaskTab { text: "HTML"; operation: "html" }
            TaskTab { text: "Markdown"; operation: "md" }
            TaskTab { text: "PDF"; operation: "pdf" }
            TaskTab { text: qsTr("AI 整理"); operation: "ai" }
        }
        AIOrganizer {
            id: ai
            Layout.fillWidth: true
            Layout.fillHeight: true
            visible: tools.aiMode
            folder: tools.currentFolder
            folders: tools.folders
            folderName: tools.folders.find(f => f.id === folder)?.title || ""
            onLocate: id => { tools.close(); tools.locateBookmark(id) }
        }
        BookmarkPicker {
            id: picker
            Layout.fillWidth: true
            Layout.fillHeight: true
            visible: !tools.report && !tools.aiMode
            enabled: !tools.running
            pages: tools.pages
        }
        WebTaskResults {
            Layout.fillWidth: true
            Layout.fillHeight: true
            visible: !!tools.report
            rows: tools.report?.rows || []
            directory: tools.report?.directory || ""
        }
        Label {
            Layout.fillWidth: true
            visible: !!text && !tools.aiMode
            text: vault.error
            textFormat: Text.PlainText
            wrapMode: Text.Wrap
            color: "#b23d31"
        }
        ProgressBar {
            visible: tools.running && !tools.aiMode
            Layout.fillWidth: true
            to: Math.max(1, picker.selection.size)
            value: Math.max(0, vault.exportProgress)
        }
        Rectangle {
            visible: !tools.aiMode
            Layout.fillWidth: true
            implicitHeight: 1
            color: Qt.alpha(palette.text, 0.1)
        }
        RowLayout {
            visible: !tools.aiMode
            Layout.fillWidth: true
            spacing: 8
            Label {
                color: Qt.alpha(palette.text, 0.72)
                id: count
                objectName: "webToolCount"
                Layout.fillWidth: true
                text: tools.report ? (tools.report.cancelled ? qsTr("已取消 · %1 项") : qsTr("共 %1 项")).arg(tools.report.rows.length)
                      : tools.running ? qsTr("已处理 %1 / %2").arg(vault.exportProgress).arg(picker.selection.size)
                                      : qsTr("已选 %1 项").arg(picker.selection.size)
            }
            DialogAction {
                visible: !!tools.report
                actionIcon: ActionButton.BackIcon
                text: qsTr("返回选择")
                objectName: "webToolBack"
                onClicked: {
                    tools.report = null;
                    tools.refreshPages();
                }
            }
            DialogAction {
                objectName: "webToolCancel"
                visible: tools.running
                actionIcon: ActionButton.StopIcon
                text: tools.stopping ? qsTr("正在取消") : qsTr("取消任务")
                enabled: !tools.stopping
                onClicked: {
                    tools.stopping = true;
                    vault.cancelExport();
                }
            }
            DialogAction {
                id: runButton
                objectName: "webToolRun"
                visible: !tools.report && !tools.running
                actionIcon: tools.exporting ? ActionButton.ExportIcon : ActionButton.StartIcon
                text: tools.exporting ? qsTr("导出 %1").arg(mode.currentItem.text) : qsTr("开始检测")
                highlighted: true
                enabled: !vault.busy && picker.selection.size > 0
                onClicked: tools.start()
            }
        }
    }
}
