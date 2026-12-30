// 只使用本地收藏摘要。筛选和排序不请求站点，也不向模型发送清单或匹配数量。
function normalized(value) {
    return String(value || "").trim().toLowerCase()
}

// 只索引站点名，不把网址里的访问参数、用户名或路径放进建议。
function siteName(url) {
    // 先截断路径，再从最后一个 @ 后取站点，避免带多个 @ 的旧网址把凭据片段当成站名。
    const address = String(url || "").trim().replace(/^(?:https?:)?\/\//i, "")
    const stop = address.search(/[/?#]/)
    const authority = stop < 0 ? address : address.slice(0, stop)
    if (/[\s\\]/.test(authority)) return ""
    const host = authority.slice(authority.lastIndexOf("@") + 1)
    const match = /^(\[[0-9a-f:.]+\]|[^:@[\]]+)(?::\d+)?$/i.exec(host)
    return match ? normalized(match[1]).replace(/^www\./, "") : ""
}

// 每条收藏保留一份修订。整条父链参与文件夹匹配，旧数据中的循环父链到首次重复为止。
function indexPages(pages, folders) {
    const byId = new Map(folders.map(f => [f.id, f]))
    // 父链只属于本次快照，同目录的条目共享只读集合。无效父链仍按首次重复截断。
    const ancestry = new Map()
    return pages.map(page => {
        if (!ancestry.has(page.parent)) {
            const parents = new Set()
            const names = []
            for (let f = byId.get(page.parent); f && !parents.has(f.id); f = byId.get(f.parent)) {
                parents.add(f.id)
                names.push(normalized(f.title))
            }
            ancestry.set(page.parent, {parents, names})
        }
        const chain = ancestry.get(page.parent)
        const sites = Array.from(new Set(page.urls.map(siteName).filter(site => !!site)))
        return {id: page.id, revision: page.revision, title: page.title, parents: chain.parents, sites: sites, cached: !!page.cached,
                search: [normalized(page.title)].concat(sites, chain.names).join("\n")}
    })
}

// 手输关键词和模型从问题中提取的原词使用同一匹配规则。空条件不能隐式扩大为全部。
function matching(rows, keyword) {
    const term = normalized(keyword)
    return term ? rows.filter(row => row.search.includes(term)) : []
}

// 优先回答用户原话，再补充最近浏览的条目、目录或常见站点。始终单独保留「全部收藏」。
function suggest(rows, folders, directory, selectedId, request) {
    const options = []
    const question = normalized(request.question)
    function add(kind, label, items, folder = "") {
        if (!label || !items.length || items.length === rows.length || options.length >= 2) return
        // 所有候选均保持快照顺序，按身份去重；同网址的两个不同收藏仍分别计数。
        if (options.some(o => o.items.length === items.length && items.every((row, i) => row.id === o.items[i].id)))
            return
        options.push({kind: kind, label: label, items: items, folder: folder, scope: folder ? "folder" : "selection"})
    }

    const terms = new Set(Array.from(request.keywords))
    // 兼容只请求阅读的模型。候选词仍限制在三个以内，避免同名收藏让匹配重复扫描全库。
    if (!terms.size) {
        for (const folder of folders) {
            const name = normalized(folder.title)
            if (name.length >= 2 && question.includes(name)) terms.add(folder.title)
            if (terms.size === 3) break
        }
        for (const row of rows) {
            if (terms.size === 3) break
            const title = normalized(row.title)
            if (title.length >= 2 && question.includes(title)) terms.add(row.title)
            for (const site of row.sites) {
                if (terms.size === 3) break
                if (question.includes(site)) terms.add(site)
            }
        }
    }
    let matched = false
    for (const term of terms) {
        const hits = matching(rows, term)
        if (hits.length) matched = true
        add("topic", term, hits)
        if (options.length === 2) break
    }
    const selected = options.length < 2 && rows.find(row => row.id === selectedId)
    if (selected) add("selected", selected.title || selected.sites[0], [selected])
    const current = options.length < 2 && folders.find(f => f.id === directory)
    if (current) add("folder", current.title, rows.filter(row => row.parents.has(directory)), directory)
    if (options.length < 2) {
        const sites = new Map()
        for (const row of rows) {
            for (const site of row.sites) {
                if (!sites.has(site)) sites.set(site, [])
                sites.get(site).push(row)
            }
        }
        const popular = Array.from(sites).filter(pair => pair[1].length > 1)
        popular.sort((a, b) => b[1].length - a[1].length)
        for (const [site, items] of popular) {
            add("site", site, items)
            if (options.length === 2) break
        }
    }
    if (options.length < 2) {
        // 仅在站点建议未填满时为目录分配列表，父目录的计数包含子目录。
        const directories = new Map()
        for (const row of rows) {
            for (const id of row.parents) {
                if (!directories.has(id)) directories.set(id, [])
                directories.get(id).push(row)
            }
        }
        const ranked = folders.filter(f => directories.has(f.id))
        ranked.sort((a, b) => directories.get(b.id).length - directories.get(a.id).length)
        for (const f of ranked) {
            if (options.length === 2) break
            add("folder", f.title, directories.get(f.id), f.id)
        }
    }
    return {options: options, missed: terms.size && !matched ? Array.from(terms)[0] : ""}
}
