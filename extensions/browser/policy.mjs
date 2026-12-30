// 扩展共用的网页来源和书签协议规则。这里仅校验数据，不接触浏览器存储。
// 网页身份只允许精确 HTTPS origin，不使用字符串后缀猜测域名。
export function originOf(value) {
  try { const url = new URL(value); return url.protocol === 'https:' && !url.username && !url.password ? url.origin : null; }
  catch { return null; }
}
// 无效来源之间也不能互相授权。
export function sameOrigin(a, b) { const origin = originOf(a); return origin !== null && origin === originOf(b); }
// 原生客户端的 UUID 大小写不同，映射键一律用小写。
export function normalizeUUID(value) { return typeof value === 'string' && /^[0-9a-f]{8}-(?:[0-9a-f]{4}-){3}[0-9a-f]{12}$/i.test(value) ? value.toLowerCase() : null; }
// 只比较浏览器能编辑的字段，保险库备注和附件不参与差异计算。
export function canonical(item) {
  return JSON.stringify({kind:item.kind,title:item.title,parentID:item.parentID?.toLowerCase() ?? null,order:item.order,urls:item.urls ?? []});
}
// 相对已确认的快照计算增量，缺失项还需由调用方核对本机删除事件。
export function delta(current, baseline = {}) {
  const changes = [], deleted = [], currentIDs = new Set();
  for (const item of current) { currentIDs.add(item.id.toLowerCase()); if (baseline[item.id.toLowerCase()] !== canonical(item)) changes.push(item); }
  for (const id of Object.keys(baseline)) if (!currentIDs.has(id)) deleted.push(id);
  return {items:changes, deleted};
}
// 写入前就地统一两份清单的身份。非法父目录不能当作顶层，删除也不能与更新重叠。
export function validateRemote(items, deleted) {
  if (!Array.isArray(items) || !Array.isArray(deleted) || items.length > 50000) throw new Error('收藏夹清单无效');
  const ids = new Set();
  for (const item of items) {
    const id = normalizeUUID(item?.id);
    const parentID = normalizeUUID(item?.parentID);
    if (!id || ids.has(id) || (item.parentID != null && !parentID) ||
        !['folder','bookmark'].includes(item.kind) || typeof item.title !== 'string' ||
        !Number.isSafeInteger(item.order)) throw new Error('收藏夹身份或字段无效');
    if (item.kind === 'folder') item.urls ??= [];
    if (!Array.isArray(item.urls) || (item.kind === 'bookmark'
      ? typeof item.urls[0] !== 'string' || !item.urls[0]
      : item.urls.length !== 0)) throw new Error('收藏网址无效');
    item.id = id;
    item.parentID = parentID;
    ids.add(id);
  }
  for (const [index, value] of deleted.entries()) {
    const id = normalizeUUID(value);
    if (!id || ids.has(id)) throw new Error('书签删除记录无效或重复');
    deleted[index] = id;
    ids.add(id);
  }
  return items;
}
