// 在独立上下文运行 Qt 界面用的纯 JS，不访问实际保险库，也不启动网络请求。
import { readFileSync } from "node:fs"
import vm from "node:vm"
import test from "node:test"
import assert from "node:assert/strict"

const filters = vm.createContext({})
vm.runInContext(readFileSync(new URL("../apps/Windows/qt/qml/BookmarkFilters.js", import.meta.url), "utf8"), filters)
const tree = vm.createContext({})
vm.runInContext(readFileSync(new URL("../apps/Windows/qt/qml/BookmarkTree.js", import.meta.url), "utf8"), tree)

test("侧栏保留孤立目录和环形分支，折叠不能泄漏子项或改写存储父链", () => {
    const rows = [["child", "b"], ["b", "a"], ["a", "b"], ["orphan", "gone"],
                  ["leaf", "orphan"], ["self", "self"], ["a", ""]].map(([id, parent]) => Object.freeze({id, parent}))
    const index = tree.build(rows)
    const visible = expanded => Array.from(tree.visible(index, expanded), r => [r.node.id, r.depth])
    assert.deepEqual(visible({}), [["a", 0], ["orphan", 0], ["self", 0]])
    const open = tree.reveal(index, {orphan:true}, "child")
    assert.deepEqual(visible(open), [["a", 0], ["b", 1], ["child", 2], ["orphan", 0], ["leaf", 1], ["self", 0]])
    assert.equal(tree.reveal(index, open, "child"), open)
    assert.equal(index.parents.get("a"), "")
    assert.equal(index.parents.get("b"), "a")
    assert.equal(rows[2].parent, "b")
})

test("一万层逆序目录可以迭代展开并直接定位末级", () => {
    const folders = Array.from({length:10000}, (_, i) => ({id:String(i), parent:i ? String(i-1) : ""})).reverse()
    const index = tree.build(folders)
    const shown = tree.visible(index, tree.reveal(index, {}, "9999"))
    assert.equal(shown.length, 10000)
    assert.equal(shown.at(-1).depth, 9999)
    assert.equal(shown.at(-1).node, folders[0])
})

test("站点建议只显示主机，不索引凭据、路径和访问参数", () => {
    assert.equal(filters.siteName("https://name@private@www.Example.org:8443/path?key=value"), "example.org")
    assert.equal(filters.siteName("https://[2001:db8::1]:8443/"), "[2001:db8::1]")
    for (const url of ["https:///path", "file:///private/path", "https://name@/path"])
        assert.equal(filters.siteName(url), "")
})

test("同目录只生成一次父链，环形路径有界，快照间不共享旧标题", () => {
    let reads = 0
    const folders = [{id: "a", parent: "b", get title() { ++reads; return "新闻" }},
                     {id: "b", parent: "a", title: "科技"}]
    const pages = Array.from({length: 100}, (_, id) => ({id, parent: "a", urls: ["https://example.org"]}))
    const rows = filters.indexPages(pages, folders)
    assert.equal(reads, 1)
    assert.equal(filters.matching(rows, "科技").length, 100)
    assert.equal(filters.matching(filters.indexPages(pages, []), "科技").length, 0)
    assert.equal(filters.matching(rows, "").length, 0)
})

test("站点候选已满时无需遍历目录，候选保留条目顺序", () => {
    const rows = ["a", "b", "a", "b"].map((site, id) => ({
        id, sites: [site], get parents() { throw new Error("不应再遍历父目录") }
    }))
    const result = filters.suggest(rows, [], "", "", {question: "", keywords: []})
    assert.deepEqual(Array.from(result.options, option => Array.from(option.items, row => row.id)), [[0, 2], [1, 3]])
})
