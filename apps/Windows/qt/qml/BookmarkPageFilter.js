.pragma library
// 一次收藏快照对应一个查询函数。索引不跨窗口、保险库或刷新复用。
function createSearch(pages) {
    let keys = null;
    // 输入由选择器去空白、转小写。首次搜索才读取字段，返回原对象以保留完整网址和顺序。
    return function(query) {
        if (!query) return pages;
        if (!keys) {
            keys = pages.map(page => ({
                title: page.title.toLowerCase(),
                url: page.url.toLowerCase(),
                page: page
            }));
        }
        const matches = [];
        for (const key of keys) {
            if (key.title.includes(query) || key.url.includes(query))
                matches.push(key.page);
        }
        return matches;
    };
}

// 按新快照的顺序取交集。网址路径区分大小写，不能用搜索索引中的小写版本。
function retained(pages, selection) {
    const next = new Set();
    if (!selection.size) return next;
    for (const page of pages) {
        if (selection.has(page.url)) next.add(page.url);
    }
    return next;
}
