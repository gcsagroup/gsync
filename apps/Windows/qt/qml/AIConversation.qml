// 单次解锁只有一条对话。只有用户确认选择才能读网页，模型的选择请求本身不接触收藏。
import QtQuick
import "BookmarkFilters.js" as Filters
import "AIClassification.js" as Classification

QtObject {
    id: chat
    required property string directory
    required property string selectedBookmark
    readonly property ListModel messages: ListModel {}
    property var history: []
    property var report: null
    property int reportIndex: -1
    property string reading: ""
    property var selectionRequest: null
    property string modelName: ""
    property string host: ""
    property string destination: ""
    property var pending: null
    readonly property bool running: pending !== null
    signal restoreDraft(string text)
    signal applied()

    function refreshModel() {
        const profile = vault.aiProfile("")
        const next = JSON.stringify([profile.provider, profile.endpoint, profile.model])
        // 保留可见对话，但不能将旧服务的历史、阅读资料或未确认的请求交给新服务。
        if (destination && destination !== next) {
            history = []
            reading = ""
            selectionRequest = null
        }
        destination = next
        modelName = profile.model || ""
        host = String(profile.endpoint || "").replace(/^https?:\/\/([^/]+).*$/i, "$1")
    }
    Component.onCompleted: refreshModel()

    // 输入栏只允许改当前服务的模型名。保存失败时仍沿用原来的模型、上下文和待确认范围。
    function switchModel(name) {
        if (!vault.opened || vault.busy || running || !name || name === modelName) return
        const profile = vault.aiProfile("")
        if (!profile.provider) return
        profile.model = name
        if (vault.saveAIProfile(profile)) refreshModel()
    }

    // 折叠状态属于这一条消息。列表回收委托后仍按原状态显示，操作明细不进入模型历史。
    function append(role, text, activity) {
        messages.append({role: role, body: text, heading: activity?.heading || "",
                         details: activity?.details || "", expanded: false})
    }
    function send(question, preset) {
        if (!vault.opened || vault.busy || running || !question) return
        selectionRequest = null
        append("user", question)
        pending = {stage: "ask", question: question, preset: preset}
        vault.askAI(question, history, reading, false)
    }
    // 邀请文字、筛选数量和待确认的修订来自同一份本地快照。只将文字保留在对话中。
    function offerReading(question, keywords, organize) {
        const folders = vault.folders()
        const rows = Filters.indexPages(vault.bookmarkPages(true), folders)
        if (!rows.length) {
            append("notice", qsTr("收藏夹里还没有可阅读的网址。"))
            return
        }
        const suggestions = Filters.suggest(rows, folders, directory, selectedBookmark, {question, keywords})
        const first = suggestions.options[0]
        let invitation = qsTr("想先筛选，还是阅读全部收藏？")
        if (suggestions.missed)
            invitation = qsTr("没找到与「%1」相关的收藏，换个关键词试试？").arg(suggestions.missed)
        else if (first?.kind === "topic")
            invitation = qsTr("找到 %1 篇与「%2」相关的收藏，要读这几篇吗？").arg(first.items.length).arg(first.label)
        append("invite", invitation)
        selectionRequest = {question, keywords, organize, rows,
            options: suggestions.options.concat([{kind: "all", scope: "all", folder: "",
                                                   label: qsTr("全部收藏"), items: rows}])}
    }
    function read(selection) {
        if (!vault.opened || vault.busy || running || !selectionRequest) return
        pending = {stage: "read", question: selectionRequest.question, keywords: selectionRequest.keywords,
                   organize: selectionRequest.organize, total: selection.count}
        selectionRequest = null
        append("selection", selection.label)
        vault.readBookmarksAI(selection.scope, selection.folder, selection.revisions, selection.refresh)
    }
    function receiveReport(result) {
        const question = pending.question
        const organize = pending.organize
        const complete = result.rows.filter(row => row.analysis?.status === "complete")
        // 追问只附上本批已核验的归纳与摘要，不附网址、目录路径或失败详情。
        const topics = (result.digest?.themes || []).map(p => p.text)
        const differences = (result.digest?.differences || []).map(p => p.text)
        reading = topics.concat(differences, complete.map(row => row.analysis.summary)).join("\n").slice(0, 16000)
        // 阅读在生成答复之前结束。先记下这一刻的清单，后续只补正文，不让结果跑到回复后面。
        reportIndex = messages.count
        report = result
        append("report", "", Classification.readingLog(result.rows, complete.length))
        pending = {stage: "answer", question: question}
        if (!complete.length) {
            publishReport(qsTr("这批收藏还没有读到完整正文，可以查看原因。"))
            return
        }
        // 逐篇分类已经过原文校验。直接使用预览的目标和依据，避免仅凭摘要再生成一套目录。
        if (organize) {
            publishReport(Classification.suggestion(result))
            return
        }
        // 回答原问题，避免把用户的问题和中间摘要再显示一次。
        vault.askAI(question, history, reading, true)
    }
    function publishReport(answer) {
        messages.setProperty(reportIndex, "body", answer)
        pending = null
    }
    function receiveAnswer(answer) {
        // 只有已完成的问答进入下轮上下文，排除邀请、附件名称和操作提示。
        history = history.slice(-8).concat([{role: "user", text: pending.question},
                                            {role: "assistant", text: answer}])
        if (pending.stage === "answer") {
            publishReport(answer)
        } else {
            append("assistant", answer)
            pending = null
        }
    }
    function recover() {
        // 阅读失败时允许重新选择。回答中断也保留已完成的阅读结果和核对入口。
        const attempt = pending
        if (attempt.stage === "answer") {
            publishReport(qsTr("已完成阅读，可以查看整理结果。"))
            return
        }
        messages.remove(messages.count - 1)
        pending = null
        if (attempt.stage === "read") {
            // 失败可能由修订变化引起，重新计算条件，不重试未经用户再次确认的旧范围。
            messages.remove(messages.count - 1)
            offerReading(attempt.question, attempt.keywords, attempt.organize)
        } else if (!attempt.preset) restoreDraft(attempt.question)
    }
    readonly property Connections events: Connections {
        target: vault
        function onAiBookmarksRequested(keywords, organize) {
            if (chat.pending?.stage !== "ask") return
            const {question, preset} = chat.pending
            chat.pending = null
            const classify = preset ? preset === "organize" : organize || Classification.isRequest(question)
            chat.offerReading(question, keywords, classify)
        }
        function onAiReportReady(result) {
            if (chat.pending?.stage === "read") chat.receiveReport(result)
        }
        function onAiAnswered(answer) {
            if (!chat.pending) return
            // 模型未按协议请求选择时，整理预设也不能在未阅读前凭空给出目录。
            if (chat.pending.preset === "organize") {
                const question = chat.pending.question
                chat.pending = null
                chat.offerReading(question, [], true)
            } else chat.receiveAnswer(answer)
        }
        function onAiMovesApplied(choices) {
            if (chat.report) chat.append("activity", "", Classification.appliedLog(chat.report, choices))
            chat.report = null
            chat.reportIndex = -1
            chat.applied()
        }
        function onChanged() {
            // 成功信号先于 changed。锁定时由工作区整体释放对话，避免恢复旧草稿。
            if (!vault.busy && chat.pending && vault.opened) chat.recover()
        }
    }
}
