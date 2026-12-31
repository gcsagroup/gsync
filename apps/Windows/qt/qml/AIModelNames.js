// 只负责模型的显示与搜索。服务返回的原始 ID 始终用于选择、保存、切换及发送请求。
.pragma library

const families = {
    gpt: "GPT", claude: "Claude", gemini: "Gemini", grok: "Grok",
    qwen: "Qwen", deepseek: "DeepSeek", llama: "Llama", gemma: "Gemma",
    mistral: "Mistral", phi: "Phi"
}

function word(part) {
    if (/^(oss|vl|tts|ocr|it|r\d+|\d+(\.\d+)?b)$/i.test(part)) return part.toUpperCase()
    return part.charAt(0).toUpperCase() + part.slice(1)
}

// 仅整理已知系列，保留命名空间、自定义别名、日期和版本信息，不猜测未知服务的命名含义。
function display(id) {
    const match = /^([a-z]+)(\d+(?:\.\d+)*)?((?:[-:][a-z0-9.]+)*)$/i.exec(id)
    if (!match || !Object.prototype.hasOwnProperty.call(families, match[1].toLowerCase())) return id
    const family = families[match[1].toLowerCase()]
    const parts = match[3].slice(1).split(/[-:]/)
    let title = family + (match[2] || "")
    if (family === "GPT" && /^\d/.test(parts[0])) title += "-" + parts.shift()
    const suffix = parts.map(word).join(" ").replace(/\b(\d{4}) (\d{2}) (\d{2})\b/g, "$1-$2-$3")
    return suffix ? title + " " + suffix : title
}

// 允许按显示名或原始 ID 搜索，如 “GPT-6.3 Astra” 和 “gpt-6.3-astra”。
function searchKey(value) {
    return value.toLowerCase().replace(/[\s:_-]+/g, " ").trim()
}

// 一次响应只构建一次索引，避免逐次按键重新处理全部名称。同名标签回退到原始 ID，不能合并不同版本。
function modelIndex(names) {
    const labels = new Map(), keys = new Map(), seen = new Set(), repeated = new Set()
    for (const id of names) {
        if (!id || keys.has(id)) continue
        const label = display(id)
        if (seen.has(label)) repeated.add(label)
        seen.add(label)
        labels.set(id, label)
        keys.set(id, searchKey(id))
    }
    if (repeated.size)
        for (const [id, label] of labels)
            if (repeated.has(label)) labels.set(id, id)
    return {ids: Array.from(keys.keys()), labels, keys}
}

// 下拉列表和提交始终传递区分大小写的原始 ID。筛选不改变服务端的排列顺序。
function matchingIds(index, text) {
    const key = searchKey(text)
    return key ? index.ids.filter(id => index.keys.get(id).includes(key)) : index.ids
}
