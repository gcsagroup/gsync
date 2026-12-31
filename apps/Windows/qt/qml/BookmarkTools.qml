// 网页工具只提交用户选中的网址，选择、进度和逐页结果在同一弹窗中切换。
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

BookmarkTaskDialog {
    id: tools
    objectName: "bookmarkToolsDialog"
    // 按整批条目数确定高度，过滤或改变勾选时窗口位置保持稳定。
    height: Math.min(parent.height - 40, single && !report ? 222 : Math.min(546,
                     report ? 184 + (report.directory ? 65 : 0) + Math.max(1, report.rows.length) * 80
                            : 308 + Math.min(6, Math.max(2, pages.length)) * 54))
    title: {
        if (report) return exporting ? qsTr("导出结果") : qsTr("检测结果")
        if (single) return exporting ? qsTr("导出网页") : qsTr("检测网址")
        return qsTr("网页工具")
    }
    property var pages: []
    property var report: null
    property bool stopping: false
    property var single: null
    readonly property int total: single ? 1 : picker.selection.size
    readonly property bool running: vault.exportProgress >= 0
    readonly property string operation: single?.operation || mode.currentItem?.operation || "check"
    readonly property bool exporting: operation !== "check"
    closeEnabled: !running
    closePolicy: closeEnabled ? Popup.CloseOnEscape : Popup.NoAutoClose
    // 单条操作不继承批量勾选。系统目录对话框返回后再次核对解锁状态。
    function beginSingle(row, op) {
        if (vault.busy || !vault.opened || !row.url) return
        const folder = op === "check" ? "" : systemUi.chooseFolder("")
        if ((op !== "check" && !folder) || vault.busy || !vault.opened) return
        vault.clearError()
        single = {operation: op, url: row.url}
        stopping = false
        open()
        vault.exportBookmarks(folder, op, [row.url])
    }

    function refreshPages() {
        pages = vault.bookmarkPages();
        picker.retainSelection(pages);
    }
    function begin() {
        vault.clearError();
        mode.currentIndex = 0;
        picker.reset();
        refreshPages();
        open();
    }
    function start() {
        if (!runButton.visible || !runButton.enabled)
            return;
        const selected = picker.selection;
        const op = operation;
        const folder = exporting ? systemUi.chooseFolder("") : "";
        // 原生对话框等待期间可能锁库或刷新收藏。只提交用户打开对话框时确认的那份选择。
        if ((op !== "check" && !folder) || !visible || !runButton.visible || !runButton.enabled
                || op !== operation || selected !== picker.selection)
            return;
        stopping = false;
        vault.exportBookmarks(folder, op, Array.from(selected));
    }
    onClosed: {
        single = null
        pages = [];
        report = null;
        picker.reset();
        vault.clearError();
    }
    Connections {
        target: vault
        function onWebTaskFinished(results, directory, cancelled) {
            if (!tools.visible) return
            tools.report = {rows: results, directory: directory, cancelled: cancelled};
        }
        function onContentsChanged() {
            if (tools.visible && !tools.single && !tools.running && !tools.report)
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
            visible: !tools.report && !tools.single
            enabled: !vault.busy
            TaskTab { text: qsTr("检测网址"); operation: "check" }
            TaskTab { text: "HTML"; operation: "html" }
            TaskTab { text: "Markdown"; operation: "md" }
            TaskTab { text: "PDF"; operation: "pdf" }
        }
        Label {
            Layout.fillWidth: true
            Layout.fillHeight: true
            visible: !!tools.single && !tools.report
            textFormat: Text.PlainText
            elide: Text.ElideMiddle
            verticalAlignment: Text.AlignVCenter
            text: tools.single?.url || ""
        }
        BookmarkPicker {
            id: picker
            Layout.fillWidth: true
            Layout.fillHeight: true
            visible: !tools.report && !tools.single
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
            visible: !!text
            text: vault.error
            textFormat: Text.PlainText
            wrapMode: Text.Wrap
            color: "#b23d31"
        }
        ProgressBar {
            visible: tools.running
            Layout.fillWidth: true
            to: Math.max(1, tools.total)
            value: Math.max(0, vault.exportProgress)
        }
        Rectangle {
            Layout.fillWidth: true
            implicitHeight: 1
            color: Qt.alpha(palette.text, 0.1)
        }
        RowLayout {
            Layout.fillWidth: true
            spacing: 8
            Label {
                color: Qt.alpha(palette.text, 0.72)
                id: count
                objectName: "webToolCount"
                Layout.fillWidth: true
                text: tools.report ? (tools.report.cancelled ? qsTr("已取消 · %1 项") : qsTr("共 %1 项")).arg(tools.report.rows.length)
                      : tools.running ? qsTr("已处理 %1 / %2").arg(vault.exportProgress).arg(tools.total)
                                      : tools.single ? "" : qsTr("已选 %1 项").arg(tools.total)
            }
            DialogAction {
                visible: !!tools.report && !tools.single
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
                visible: !tools.report && !tools.running && !tools.single
                actionIcon: tools.exporting ? ActionButton.ExportIcon : ActionButton.StartIcon
                text: tools.exporting ? qsTr("导出 %1").arg(mode.currentItem.text) : qsTr("开始检测")
                highlighted: true
                enabled: vault.opened && !vault.busy && picker.selection.size > 0
                onClicked: tools.start()
            }
        }
    }
}
