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
    return value.trim().toLowerCase().replace(/[\s:-]+/g, " ")
}
