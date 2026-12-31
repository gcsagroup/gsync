.pragma library
// Windows 路径显示与目录输入共用的纯函数，不探测文件系统，也不解析链接。

// 仅转换盘符和 UNC 路径的分隔符。WebDAV 地址及相对服务路径必须保留原文。
function nativePath(value) {
    return /^(?:[a-z]:[\\/]|[\\/]{2})/i.test(value) ? value.replace(/\//g, "\\") : value;
}

// 优先保留根、文件名和末级目录。测量函数由界面按实际字体提供，不改变可复制的完整路径。
function compactPath(value, available, measure) {
    if (!value || measure(value) <= available) return value;
    const match = value.match(/^(?:[a-z]:\\|\\\\[^\\]+\\[^\\]+\\|https?:\/\/[^/]+\/|\/)/i);
    if (!match) return value;
    const root = match[0], separator = root.slice(-1);
    const parts = value.slice(root.length).split(separator);
    const trailing = parts[parts.length - 1] === "";
    if (trailing) parts.pop();
    if (parts.length < 2) return value;
    let suffix = separator + parts.pop() + (trailing ? separator : "");
    if (parts.length > 1 && measure(root + "…" + separator + parts[parts.length - 1] + suffix) <= available)
        suffix = separator + parts.pop() + suffix;

    // 至少省略一段，按完整目录边界二分，避免逐级测量越来越长的前缀。
    function candidate(count) {
        const prefix = count ? parts.slice(0, count).join(separator) + separator : "";
        return root + prefix + "…" + suffix;
    }
    let low = 0, high = parts.length - 1;
    while (low < high) {
        const mid = Math.ceil((low + high) / 2);
        if (measure(candidate(mid)) <= available) low = mid;
        else high = mid - 1;
    }
    return candidate(low);
}
