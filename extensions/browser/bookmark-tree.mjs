// 浏览器原生树和保险库目录的身份转换。只处理传入的快照，不读写浏览器或服务器。
// 内置目录按角色跨语言匹配，本地标题由各浏览器管理。
export const ROOTS = Object.freeze({
  toolbar:'62b3a4bb-4826-4856-8fb2-cff155b7d801',
  other:'62b3a4bb-4826-4856-8fb2-cff155b7d802',
  mobile:'62b3a4bb-4826-4856-8fb2-cff155b7d803',
  menu:'62b3a4bb-4826-4856-8fb2-cff155b7d804'
});

function rootKind(node,index) {
  if (node.folderType==='bookmarks-bar') return 'toolbar';
  if (['other','mobile'].includes(node.folderType)) return node.folderType;
  if (node.id==='1'||node.id==='toolbar_____') return 'toolbar';
  if (node.id==='2'||node.id==='unfiled_____') return 'other';
  if (node.id==='3'||node.id==='mobile______') return 'mobile';
  if (node.id==='menu________') return 'menu';
  return index===0?'toolbar':'other';
}

function excluded(node) {
  return node.unmodifiable || node.type === 'separator';
}

// 预览、采集与写后核对共享同一遍历规则。保留浏览器原始位置，跳过不允许写入的子树。
export function* browserNodes(trees) {
  const roots = trees[0]?.children;
  if (!roots?.length) throw new Error('无法读取浏览器收藏夹根目录');
  const stack = [{children:roots, parent:null, index:0}];
  while (stack.length) {
    const frame = stack.at(-1);
    if (frame.index === frame.children.length) {
      stack.pop();
      continue;
    }
    const order = frame.index++, node = frame.children[order];
    if (excluded(node)) continue;
    yield {node, order, parent:frame.parent};
    if (node.children?.length) stack.push({children:node.children, parent:node.id, index:0});
  }
}

// 在本轮映射上分配新身份。父项先于子项，便于首次匹配和按反序安全删除。
export function browserSnapshot(trees, mapping) {
  const nodes = [], local = {}, rootMap = {}, reserved = new Map();
  let mappingChanged = false;
  for (const {node, order, parent} of browserNodes(trees)) {
    const role = parent === null ? rootKind(node,order) : null;
    const id = role ? ROOTS[role] : mapping[node.id] ?? crypto.randomUUID();
    if (local[id]) throw new Error('浏览器收藏夹身份重复，请核对目录映射');
    if (mapping[node.id] !== id) {
      mapping[node.id] = id;
      mappingChanged = true;
    }
    local[id] = node.id;
    if (role) rootMap[id] = node.id;
    // 不受同步管理的节点仍占用真实索引，计算写入位置时要为它们留位。
    node.children?.forEach((child,index) => {
      if (!excluded(child)) return;
      if (!reserved.has(id)) reserved.set(id,new Set());
      reserved.get(id).add(index);
    });
    nodes.push({
      id, kind:node.url?'bookmark':'folder', title:node.title??'', order,
      parentID:role?null:mapping[parent], urls:node.url?[node.url]:[],
      fields:role?{browserRoot:role}:{}, notes:'', tags:[], attachments:[], sourceData:{}
    });
  }
  return {nodes, mapping, local, rootMap, reserved, mappingChanged};
}

const systemIDs = new Set(Object.values(ROOTS));

// 其他浏览器的根在本机可能表现为普通目录，始终按保险库身份判断。
export function isBrowserRoot(id) {
  return systemIDs.has(id);
}

// 每条父链只走一次。遇到环时仅断开一个环内目录，保留挂在该环上的正常子树。
function breakCycles(plan, fallback) {
  const visited = new Map();
  for (const start of plan.values()) {
    if (start.kind !== 'folder' || visited.has(start.id)) continue;
    let folder = start;
    while (folder && !visited.has(folder.id)) {
      visited.set(folder.id, start.id);
      folder = plan.get(folder.parentID);
    }
    if (folder && visited.get(folder.id) === start.id) folder.parentID = fallback;
  }
}

// 远端快照按浏览器实际可用的根投影。先写父目录再写子项，包括两个已有目录互换层级的情况。
// 仅在副本中修复缺失父目录和循环引用，不修改宿主返回的对象。
export function* browserWritePlan(items, {nodes, local, rootMap, reserved}) {
  const roots = Object.keys(rootMap);
  if (!roots.length) throw new Error('没有可写的浏览器收藏夹根目录');
  const fallback = rootMap[ROOTS.toolbar] ? ROOTS.toolbar : roots[0];
  const other = rootMap[ROOTS.other] ? ROOTS.other : fallback;
  const folders = new Set(roots), referenced = new Set();
  for (const item of items) {
    if (isBrowserRoot(item.id) && item.kind !== 'folder') throw new Error('浏览器内置目录类型无效');
    if (item.kind === 'folder') folders.add(item.id);
    if (item.parentID) referenced.add(item.parentID);
  }
  // 远端删除目录的同时，本机可能刚在里面新增书签。仍可访问的父目录继续承载子项，
  // 由后续单项删除检查保护整条目录链，不能先把子项移到工具栏再删空目录。
  const queue = [...roots];
  for (const item of nodes) {
    if (item.kind === 'folder' && referenced.has(item.id) && !folders.has(item.id)) {
      folders.add(item.id);
      queue.push(item.id);
    }
  }
  const plan = new Map();
  for (const item of [...items].sort((a,b) => a.order-b.order || a.id.localeCompare(b.id))) {
    if (rootMap[item.id]) continue;
    const system = isBrowserRoot(item.id);
    // 其他浏览器的空系统根不生成同名目录；已有映射或有内容时借用“其他书签”承载。
    if (system && !local[item.id] && !referenced.has(item.id)) continue;
    const parentID = system ? other : folders.has(item.parentID) ? item.parentID : fallback;
    plan.set(item.id, {...item,parentID});
  }
  breakCycles(plan, fallback);
  const children = new Map();
  for (const item of plan.values()) {
    if (!children.has(item.parentID)) children.set(item.parentID, []);
    children.get(item.parentID).push(item);
  }
  for (let i=0; i<queue.length; i++) {
    const skipped = reserved.get(queue[i]);
    let position = 0;
    for (const item of children.get(queue[i]) ?? []) {
      // 保险库的排序值可能稀疏或相等。按同级相对顺序生成本机基线，避免反复回写位置。
      while (skipped?.has(position)) position++;
      item.order = position++;
      yield item;
      if (item.kind === 'folder') queue.push(item.id);
    }
  }
}
