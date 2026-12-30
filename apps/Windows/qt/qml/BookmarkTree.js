// 仅为 Qt 侧栏投影当前目录快照。显示时修复的父链不写回保险库，不替代实际移动时的校验。

// 同一身份只显示一次。缺失父目录时保留子树，环内按稳定 ID 选一处断开，避免排序变化引起根节点跳动。
function build(folders) {
    const nodes = new Map(), parents = new Map(), children = new Map()
    for (const folder of folders) {
        if (!folder.id || nodes.has(folder.id)) continue
        nodes.set(folder.id, folder)
    }
    for (const [id, folder] of nodes)
        parents.set(id, nodes.has(folder.parent) ? folder.parent : "")

    // 已处理的链路可直接复用。逆序输入的深目录也只需遍历每条父边一次。
    const done = new Set()
    for (const id of nodes.keys()) {
        if (done.has(id)) continue
        const path = new Set()
        let next = id
        while (next && !done.has(next) && !path.has(next)) {
            path.add(next)
            next = parents.get(next)
        }
        if (path.has(next)) {
            let root = next
            for (let p = parents.get(next); p !== next; p = parents.get(p))
                if (p < root) root = p
            parents.set(root, "")
        }
        for (const item of path) done.add(item)
    }
    for (const [id, node] of nodes) {
        const parent = parents.get(id)
        if (!children.has(parent)) children.set(parent, [])
        children.get(parent).push(node)
    }
    return {parents, children}
}

// 只展开可见分支。索引已经去重和断环，切换展开状态无需重复构造访问集合。
function visible(index, expanded) {
    const result = [], stack = []
    function pushChildren(id, depth) {
        const list = index.children.get(id)
        if (list) for (let i = list.length - 1; i >= 0; --i) stack.push({node: list[i], depth})
    }
    pushChildren("", 0)
    while (stack.length) {
        const row = stack.pop()
        result.push(row)
        if (expanded[row.node.id]) pushChildren(row.node.id, row.depth + 1)
    }
    return result
}

// 搜索定位与键盘返回都使用显示父链。目标已可见时复用原状态，避免刷新整个列表。
function reveal(index, expanded, id) {
    let next = expanded
    for (let p = index.parents.get(id); p; p = index.parents.get(p)) {
        if (expanded[p]) continue
        if (next === expanded) next = Object.assign({}, expanded)
        next[p] = true
    }
    return next
}
