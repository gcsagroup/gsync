// 浏览器书签回归使用独立内存树。保留原生编号、同级索引和存储副本的边界，避免共享引用掩盖漏写。
export function mockBrowser() {
  let next = 10;
  const saved = {}, nodes = new Map([
    ['0',{id:'0',title:''}],
    ['1',{id:'1',parentId:'0',title:'书签栏',index:0}],
    ['2',{id:'2',parentId:'0',title:'其他书签',index:1}],
    ['3',{id:'3',parentId:'1',title:'本地收藏',url:'https://example.com/local',index:0}]
  ]);
  const children = id => [...nodes.values()].filter(n => n.parentId === id).sort((a,b) => a.index-b.index);
  const tree = id => {
    const node = nodes.get(id);
    return node.url ? {...node} : {...node,children:children(id).map(n => tree(n.id))};
  };
  function place(node, {parentId, index}) {
    const siblings = children(parentId).filter(n => n !== node);
    siblings.splice(index, 0, node);
    node.parentId = parentId;
    siblings.forEach((child, i) => child.index = i);
    nodes.set(node.id, node);
    return {...node};
  }
  const local = {
    async get(keys) {
      return structuredClone(Object.fromEntries([keys].flat().filter(k => Object.hasOwn(saved,k)).map(k => [k,saved[k]])));
    },
    async set(values) { Object.assign(saved, structuredClone(values)); },
    async remove(keys) { for (const key of [keys].flat()) delete saved[key]; }
  };
  const bookmarks = {
    async getTree() { return [tree('0')]; },
    async get(id) {
      if (!nodes.has(id)) throw new Error('书签已不存在');
      return [{...nodes.get(id)}];
    },
    async getChildren(id) { return children(id).map(n => ({...n})); },
    async create(value) {
      while (nodes.has(String(next))) next++;
      return place({...value,id:String(next++)}, value);
    },
    async update(id, value) { return {...Object.assign(nodes.get(id), value)}; },
    async move(id, value) {
      const node = nodes.get(id), oldParent = node.parentId;
      for (let parent = value.parentId; parent; parent = nodes.get(parent)?.parentId) {
        if (parent === id) throw new Error('不能移动到自己的子目录');
      }
      const moved = place(node, value);
      if (oldParent !== value.parentId) children(oldParent).forEach((child,i) => child.index = i);
      return moved;
    },
    async remove(id) {
      if (children(id).length) throw new Error('目录不为空');
      const parent = nodes.get(id).parentId;
      nodes.delete(id);
      children(parent).forEach((child,i) => child.index = i);
    }
  };
  return {api:{storage:{local},bookmarks},saved,nodes};
}
