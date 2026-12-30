// 在独立上下文运行 Qt 界面用的纯 JS，不访问实际保险库，也不启动网络请求。
import { readFileSync } from "node:fs"
import vm from "node:vm"
import test from "node:test"
import assert from "node:assert/strict"

const filters = vm.createContext({})
vm.runInContext(readFileSync(new URL("../apps/Windows/qt/qml/BookmarkFilters.js", import.meta.url), "utf8"), filters)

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
