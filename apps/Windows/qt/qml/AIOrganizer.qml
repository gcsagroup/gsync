// AI 标签按条目而非单个网址选择。阅读、核对建议、确认移动依次进行，锁定会丢弃预览。
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

ColumnLayout {
    id: organizer
    required property string folder
    property string folderName
    required property var folders
    property var pages: []
    property var report: null
    property bool moving: false
    property string modelName: ""
    property string serviceHost: ""
    readonly property int itemCount: scope.currentIndex === 0 ? picker.selection.size : scopedPages.length
    readonly property bool reading: vault.exportProgress >= 0
    spacing: 12
    readonly property var scopedPages: {
        if (!folder || scope.currentIndex !== 1) return pages
        const parents = new Map(folders.map(f => [f.id, f.parent]))
        return pages.filter(p => {
            const seen = new Set()
            for (let id = p.parent; id && !seen.has(id); id = parents.get(id)) {
                if (id === folder) return true
                seen.add(id)
            }
            return false
        })
    }
    signal locate(string id)
    // 选择页只保留用于确认发送目标的显示信息，不把模型密钥放入整理页面的状态。
    function refreshModel() {
        const profile = vault.aiProfile("")
        modelName = profile.model || ""
        serviceHost = String(profile.endpoint || "").replace(/^https?:\/\/([^/]+).*$/i, "$1")
    }
    function startReading() {
        const selected = scope.currentIndex === 0
        const rows = selected ? pages.filter(p => picker.selection.has(p.id)) : scopedPages
        const revisions = {}
        for (const p of rows) revisions[p.id] = p.revision
        vault.readBookmarksAI(selected ? "selection" : scope.currentIndex === 1 && folder ? "folder" : "all",
                              folder, revisions)
    }
    function begin(selectedId, selectedUrls) {
        refreshModel()
        pages = vault.bookmarkPages(true)
        picker.reset()
        // 网页检测按 URL 选择，只有唯一映射到一条收藏时才带入 AI 范围。
        const byUrl = new Map()
        for (const p of pages)
            for (const url of new Set(p.urls)) byUrl.set(url, byUrl.has(url) ? "" : p.id)
        const ids = new Set()
        if (pages.some(p => p.id === selectedId)) ids.add(selectedId)
        for (const url of selectedUrls) if (byUrl.get(url)) ids.add(byUrl.get(url))
        picker.selection = ids
        scope.currentIndex = ids.size ? 0 : 1
    }
    function reset() {
        modelName = ""
        serviceHost = ""
        pages = []
        report = null
        moving = false
        picker.reset()
    }
    Connections {
        target: vault
        function onAiReportReady(result) { organizer.report = result }
        function onAiMovesApplied() { organizer.report = null; organizer.pages = vault.bookmarkPages(true); picker.reset() }
        function onChanged() { if (!vault.busy) organizer.moving = false }
        function onLocked() { organizer.reset(); settings.close() }
    }
    RowLayout {
        visible: !organizer.report
        Layout.fillWidth: true
        Label { Layout.fillWidth: true; text: qsTr("读取范围"); font.pixelSize: 16; font.weight: Font.DemiBold }
        BoundedComboBox {
            id: scope
            objectName: "aiScope"
            Layout.preferredWidth: Math.min(272, organizer.width / 2)
            enabled: !vault.busy
            model: organizer.folder ? [qsTr("所选收藏"), qsTr("当前目录及子目录 · ") + organizer.folderName, qsTr("整个收藏夹")]
                                    : [qsTr("所选收藏"), qsTr("整个收藏夹")]
        }
    }
    BookmarkPicker {
        id: picker
        Layout.fillWidth: true
        Layout.fillHeight: true
        visible: !organizer.report && scope.currentIndex === 0
        enabled: !vault.busy
        pages: organizer.pages
        keyField: "id"
    }
    Surface {
        Layout.fillHeight: true
        Layout.fillWidth: true
        visible: !organizer.report && scope.currentIndex !== 0
        ListView {
            boundsBehavior: Flickable.StopAtBounds
            id: scopedList
            anchors.fill: parent
            anchors.margins: 6
            clip: true
            model: organizer.scopedPages
            ScrollBar.vertical: ScrollBar {}
            delegate: Item {
                id: scopeRow
                required property var modelData
                width: scopedList.width - 12
                height: 52
                RowLayout {
                    anchors.fill: parent
                    anchors.leftMargin: 10
                    spacing: 12
                    BookmarkIcon { address: scopeRow.modelData.url }
                    ColumnLayout {
                        spacing: 2
                        Layout.fillWidth: true
                        Label { Layout.fillWidth: true; font.weight: Font.DemiBold; textFormat: Text.PlainText; elide: Text.ElideRight; text: scopeRow.modelData.title || scopeRow.modelData.url }
                        Label { Layout.fillWidth: true; font.pixelSize: 12; color: Qt.alpha(palette.text, 0.66); textFormat: Text.PlainText; elide: Text.ElideMiddle; text: scopeRow.modelData.url }
                    }
                }
            }
        }
        Label { anchors.centerIn: parent; visible: !scopedList.count; text: qsTr("这个范围内没有收藏") }
    }
    AIReview {
        id: preview
        Layout.fillWidth: true
        Layout.fillHeight: true
        visible: !!organizer.report
        report: organizer.report
        enabled: !vault.busy
        onLocate: id => organizer.locate(id)
    }
    ProgressBar { Layout.fillWidth: true; visible: organizer.reading; indeterminate: vault.exportProgress >= organizer.itemCount; to: Math.max(1, organizer.itemCount); value: Math.max(0, vault.exportProgress) }
    Label {
        Layout.fillWidth: true
        visible: !!text && !settings.visible
        textFormat: Text.PlainText
        wrapMode: Text.Wrap
        color: "#b23d31"
        text: vault.error
    }
    RowLayout {
        visible: !organizer.report && !organizer.reading
        Layout.fillWidth: true
        spacing: 8
        GlyphButton {
            objectName: "aiEditSettings"
            label: qsTr("模型设置")
            glyph: "\uE713"
            enabled: !vault.busy
            onClicked: settings.begin(false)
        }
        ColumnLayout {
            Layout.fillWidth: true
            spacing: 2
            Label {
                Layout.fillWidth: true
                textFormat: Text.PlainText
                elide: Text.ElideMiddle
                font.weight: Font.DemiBold
                text: organizer.modelName ? organizer.modelName + "  ·  " + organizer.serviceHost : qsTr("设置读取模型")
            }
            Label {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                font.pixelSize: 12
                color: Qt.alpha(palette.text, 0.70)
                text: qsTr("读取时将发送所选网页正文和候选目录名称。")
            }
        }
    }
    Rectangle { Layout.fillWidth: true; implicitHeight: 1; color: Qt.alpha(palette.text, 0.10) }
    RowLayout {
        Layout.fillWidth: true
        Label {
            Layout.fillWidth: true
            color: Qt.alpha(palette.text, 0.72)
            text: organizer.reading ? qsTr("已处理 %1 篇").arg(vault.exportProgress)
                  : organizer.report ? qsTr("已选移动 %1 项").arg(preview.selected.length)
                  : scope.currentIndex === 0 ? qsTr("已选 %1 项").arg(picker.selection.size) : qsTr("共 %1 篇").arg(organizer.scopedPages.length)
        }
        DialogAction {
            visible: organizer.reading
            actionIcon: ActionButton.StopIcon
            text: qsTr("取消任务")
            onClicked: vault.cancelAI()
        }
        DialogAction {
            visible: !!organizer.report
            enabled: !vault.busy
            actionIcon: ActionButton.BackIcon
            text: qsTr("返回选择")
            onClicked: { vault.clearError(); organizer.report = null }
        }
        DialogAction {
            id: start
            objectName: "aiRead"
            visible: !organizer.reading && !organizer.report
            enabled: !vault.busy && (scope.currentIndex === 0 ? picker.selection.size > 0 : organizer.scopedPages.length > 0)
            highlighted: true
            actionIcon: ActionButton.StartIcon
            text: organizer.modelName ? qsTr("读取全文") : qsTr("配置并读取")
            onClicked: organizer.modelName ? organizer.startReading() : settings.begin(true)
        }
        DialogAction {
            objectName: "aiApply"
            visible: !!organizer.report
            enabled: !vault.busy && preview.selected.length > 0 && preview.selected.every(e => e.destination || e.newFolder.trim())
            highlighted: true
            actionIcon: ActionButton.ConfirmIcon
            text: qsTr("应用分类")
            onClicked: { organizer.moving = true; vault.applyBookmarkMoves(preview.selected) }
        }
    }
    AISettingsDialog {
        id: settings
        onSaved: {
            organizer.refreshModel()
            if (settings.reading) organizer.startReading()
        }
    }
}
