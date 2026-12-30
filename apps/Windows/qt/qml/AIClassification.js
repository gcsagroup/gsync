// 分类文字只在本机生成。阅读上下文只提取归纳与完整摘要，目录、标题和原文依据仅供当前会话展示。

// 与 Qt 请求上限一致，按 UTF-16 单元截断但不拆开代理对。已满时不再拼接后续文章。
function readingContext(digest, complete) {
    let result = ""
    let first = true
    function append(text) {
        if (!first) result += "\n"
        first = false
        const remaining = 16000 - result.length
        if (!remaining) return false
        if (text.length <= remaining) {
            result += text
            return result.length < 16000
        }
        const last = text.charCodeAt(remaining - 1)
        result += text.slice(0, last >= 0xd800 && last <= 0xdbff ? remaining - 1 : remaining)
        return false
    }
    for (const group of [digest?.themes || [], digest?.differences || []])
        for (const point of group)
            if (!append(point.text || "")) return result
    for (const row of complete)
        if (row.analysis?.status === "complete" && !append(row.analysis.summary || "")) break
    return result
}

// 兼容仍只返回通用筛选动作的模型。仅在已请求选取收藏时匹配明确的归档用语，
// 避免把“整理文章要点”或常规问答误判为需要移动收藏。
function isRequest(question) {
    return /(?:整理|分类|归档)(?:一下|下)?(?:我的|这批|这些|全部|所有)?(?:收藏夹?|书签)(?:[，。！？、,\s]|$)|(?:收藏夹?|书签)(?:进行|按主题)?(?:分类|归档|归类)/.test(question)
}

// 标题和网页引文可能有换行，不能让它们看起来像另一条分类。完整依据保留在整理结果里。
function singleLine(text) {
    return String(text || "").replace(/\s+/g, " ").trim()
}

function excerpt(reason) {
    const characters = Array.from(singleLine(reason))
    return characters.length > 60 ? characters.slice(0, 60).join("") + "…" : characters.join("")
}

// 只在当前消息中保留阅读时的标题与状态。应用分类、后续阅读或收藏改名都不能改变旧记录。
function readingLog(rows, completed) {
    const unread = rows.length - completed
    const heading = qsTr("已读 %1 篇").arg(completed) + (unread ? qsTr(" · %1 篇待补读").arg(unread) : "")
    const details = rows.map(row => {
        const status = row.analysis?.status !== "complete" ? qsTr("待补读")
                     : row.cached ? qsTr("已读（缓存）") : qsTr("已读")
        return status + "　" + (singleLine(row.title) || qsTr("未命名收藏"))
    })
    return {heading, details: details.join("\n")}
}

// 未应用时使用报告中的建议，应用后只统计提交成功的选择。始终按报告逐行遍历，
// 目录按首次出现排列，不按异步完成顺序或用户点选复选框的顺序重新分组。
function describe(report, choices = null) {
    const folders = new Map(report.folders.map(f => [f.id, f.name]))
    const accepted = choices ? new Map(choices.map(choice => [choice.id, choice])) : null
    const totals = new Map()
    const lines = []
    for (const row of report.rows) {
        const target = accepted ? accepted.get(row.id) : row
        if (!target) continue
        const ready = row.analysis?.status === "complete"
        // 缓存中的目录可能已经删除或改名。只信任本次预览仍有效的目标。
        const name = target.destination ? folders.get(target.destination) : target.newFolder?.trim()
        let label = ready ? qsTr("待选目录") : qsTr("待补读")
        if (ready && name) {
            label = singleLine(name)
            const key = target.destination || "new:" + name
            if (!totals.has(key)) totals.set(key, {label, count: 0})
            totals.get(key).count++
        }
        const title = singleLine(row.title) || qsTr("未命名收藏")
        let line = (lines.length + 1) + ". " + title + "  →  " + label
        if (!accepted && ready && name && row.reason)
            line += "\n    “" + excerpt(row.reason) + "”"
        lines.push(line)
    }
    const groups = Array.from(totals.values(), group => group.label + " " + qsTr("%1 篇").arg(group.count))
    return {groups: groups.join("  ·  "), lines}
}

// 建议是回答正文，应用结果是稍后才发生的操作。后者按实际提交内容单独折叠。
function suggestion(report) {
    const {groups, lines} = describe(report)
    const heading = groups ? qsTr("分类建议") + "  ·  " + groups : qsTr("分类建议")
    return [heading].concat(lines).join("\n\n")
}

function appliedLog(report, choices) {
    const {groups, lines} = describe(report, choices)
    return {heading: qsTr("已应用分类 · %1 篇").arg(lines.length), details: [groups].concat(lines).join("\n")}
}
