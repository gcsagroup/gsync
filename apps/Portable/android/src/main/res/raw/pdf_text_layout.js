// 在离线页面上读取每个可见字符的实际字框，所有坐标与同一帧 WebView 画面共用。
(function (viewWidth, startPixels, lengthPixels, lastPage) {
    const cssScale = window.innerWidth / viewWidth;
    const start = startPixels * cssScale;
    const end = start + lengthPixels * cssScale;
    const viewport = {left: 0, right: window.innerWidth, top: start, bottom: end};
    const range = document.createRange();
    const runs = [];
    const crossings = [];
    let units = 0;

    function intersects(r, clip) {
        return r.width > 0 && r.height > 0 && r.right > clip.left && r.left < clip.right &&
            r.bottom > clip.top && r.top < clip.bottom;
    }

    // 接近纸张下缘时尽量整行、整图换页。超高的元素仍然可以跨页。
    function band(r) {
        if (!lastPage && r.bottom > start + (end - start) * .85 && r.top < end) {
            crossings.push([r.top, r.bottom]);
        }
    }

    function textNode(node, style, clip) {
        const value = node.nodeValue;
        if (!value) return;
        const pre = /^(pre|pre-wrap|break-spaces)$/.test(style.whiteSpace);
        function collect(lo, hi) {
            range.setStart(node, lo);
            range.setEnd(node, hi);
            const rects = Array.from(range.getClientRects());
            if (!rects.some(r => intersects(r, clip))) return;
            if (hi - lo > 64 && rects.some(r => !intersects(r, clip))) {
                let mid = lo + Math.floor((hi - lo) / 2);
                if (value.charCodeAt(mid) >= 0xdc00 && value.charCodeAt(mid) <= 0xdfff) ++mid;
                collect(lo, mid);
                collect(mid, hi);
                return;
            }
            for (let i = lo; i < hi;) {
                const cp = value.codePointAt(i);
                range.setStart(node, i);
                i += cp > 0xffff ? 2 : 1;
                range.setEnd(node, i);
                const r = range.getBoundingClientRect();
                if (!intersects(r, clip)) continue;
                let s = String.fromCodePoint(cp);
                if (pre && (s === '\n' || s === '\r')) continue;
                if (/^[\t\n\f\r]$/.test(s)) s = ' ';
                if (style.textTransform === 'uppercase') s = s.toLocaleUpperCase();
                if (style.textTransform === 'lowercase') s = s.toLocaleLowerCase();
                const chars = Array.from(s);
                const width = r.width / chars.length;
                chars.forEach((ch, j) => {
                    const x = r.left + j * width;
                    const block = ch.codePointAt(0) >>> 8;
                    const prev = runs[runs.length - 1];
                    // 中英文均按浏览器字距定位，只合并真正等宽且相邻的字符。
                    if (prev && prev.block === block && Math.abs(prev.w - width) < .005 &&
                        Math.abs(prev.x + prev.n * prev.w - x) < .05 &&
                        Math.abs(prev.y - r.top) < .05 && Math.abs(prev.h - r.height) < .05) {
                        prev.s += ch;
                        ++prev.n;
                    } else {
                        runs.push({s:ch, x:x, y:r.top, w:width, h:r.height, n:1, block:block});
                    }
                });
                if (++units > 600000 || runs.length > 30000) throw Error('单页文字过多');
            }
            for (const r of rects) if (intersects(r, clip)) band(r);
        }
        collect(0, value.length);
    }

    function visit(element, clip) {
        if (/^(SCRIPT|STYLE|NOSCRIPT|TEMPLATE|TEXTAREA)$/.test(element.tagName)) return;
        const style = getComputedStyle(element);
        if (style.display === 'none' || Number(style.opacity) === 0 || style.contentVisibility === 'hidden') return;
        if (style.clip !== 'auto' && /^rect\(0px,? 0px,? 0px,? 0px\)$/.test(style.clip)) return;
        const clipsX = /^(hidden|clip|scroll|auto)$/.test(style.overflowX);
        const clipsY = /^(hidden|clip|scroll|auto)$/.test(style.overflowY);
        // visibility 可以被子元素覆盖，不能跳过整个子树。隐藏的图片本身不参与换页。
        const image = element.tagName === 'IMG' && style.visibility === 'visible';
        // 每页都会遍历完整文档，普通容器既不裁剪也不产生分页边界，无需向 WebView 查询字框。
        const box = clipsX || clipsY || image ? element.getBoundingClientRect() : null;
        if (clipsX || clipsY) {
            clip = {left: clipsX ? Math.max(clip.left, box.left) : clip.left,
                    right: clipsX ? Math.min(clip.right, box.right) : clip.right,
                    top: clipsY ? Math.max(clip.top, box.top) : clip.top,
                    bottom: clipsY ? Math.min(clip.bottom, box.bottom) : clip.bottom};
            if (clip.left >= clip.right || clip.top >= clip.bottom) return;
        }
        if (image && intersects(box, clip)) band(box);
        for (let child = element.firstChild; child; child = child.nextSibling) {
            if (child.nodeType === 1) visit(child, clip);
            else if (child.nodeType === 3 && style.visibility === 'visible') textNode(child, style, clip);
        }
    }

    visit(document.body, viewport);
    let cut = end;
    crossings.sort((a, b) => b[1] - a[1]);
    for (const pair of crossings) {
        if (pair[0] < cut && pair[1] > cut && pair[0] - start >= (end - start) * .85) cut = pair[0];
    }
    const advance = Math.max(1, Math.min(lengthPixels, Math.floor((cut - start) / cssScale + .00001)));
    const boundary = start + advance * cssScale;
    return [1 / cssScale, advance, runs.filter(r => {
        const middle = r.y + r.h / 2;
        return middle >= start && middle < boundary;
    }).map(r => [r.s, r.x, r.y, r.w, r.h])];
})
