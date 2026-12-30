// 本机和直连共用的合并引擎测试。所有浏览器操作和远端回执均为合成数据。
import assert from 'node:assert/strict';
import test from 'node:test';
import {webcrypto} from 'node:crypto';
import {BookmarkSync} from '../extensions/browser/bookmarks.mjs';
import {mockBrowser} from './bookmark-fixture.mjs';

if (!globalThis.crypto) globalThis.crypto = webcrypto;

function fixture() {
  const browser = mockBrowser(), remote = new Map(), deleted = new Set();
  const native = async ({items=[], deleted:removed=[]}) => {
    for (const item of items) {
      deleted.delete(item.id);
      remote.set(item.id, structuredClone(item));
    }
    for (const id of removed) {
      deleted.add(id);
      remote.delete(id);
    }
    return {items:structuredClone([...remote.values()]), deleted:[...deleted]};
  };
  return {...browser, remote, deleted, sync:new BookmarkSync(browser.api, native)};
}

// 预览不能用过期映射覆盖后台正在合并的结果，未确认的请求也不能分配持久身份。
test('预览和未确认首次接入只读，忽略分隔线和受管理目录', async () => {
  const {sync, saved, nodes} = fixture();
  nodes.set('4',{id:'4',parentId:'1',index:1,type:'separator'});
  nodes.set('5',{id:'5',parentId:'1',index:2,unmodifiable:'managed'});
  nodes.set('6',{id:'6',parentId:'5',index:0,url:'https://example.invalid/managed'});
  assert.deepEqual(await sync.preview(), {localCount:1,remoteCount:0,connected:false});
  assert.deepEqual(saved, {});
  await assert.rejects(sync.sync(), /首次合并/);
  assert.equal(saved.bookmarkMapping, undefined);
});

// 删除只有在远端确认并且本地不再使用该编号时才释放。稳定同步不重写整份映射。
test('清理失效编号并避免重复保存未变化的映射', async () => {
  const {sync, api, saved, nodes} = fixture();
  await sync.sync({firstConfirmed:true});
  const set = api.storage.local.set;
  let writes = 0;
  api.storage.local.set = values => {
    if (values.bookmarkMapping) writes++;
    return set(values);
  };
  await sync.sync();
  assert.equal(writes, 0);
  await sync.recordRemoval('3', {node:nodes.get('3')});
  nodes.delete('3');
  await sync.sync();
  assert.equal(saved.bookmarkMapping['3'], undefined);
  assert.equal(writes, 1);
});

// 单次回读异常无法证明书签已消失。保留原身份和基线，下一次能在原节点完成改名。
test('回读异常或返回空列表都不能重复创建书签', async () => {
  for (const empty of [false,true]) {
    const {sync, saved, api, nodes, remote} = fixture();
    await sync.sync({firstConfirmed:true});
    const id = saved.bookmarkMapping['3'], before = saved.bookmarkBaseline[id];
    remote.get(id).title = '远端改名';
    const get = api.bookmarks.get;
    api.bookmarks.get = async () => {
      if (empty) return [];
      throw new Error('回读失败');
    };
    await assert.rejects(sync.sync(), /回读失败|未找到/);
    assert.equal(saved.bookmarkBaseline[id], before);
    assert.equal(nodes.size, 4);
    api.bookmarks.get = get;
    await sync.sync();
    assert.equal(nodes.get('3').title, '远端改名');
    assert.equal(nodes.size, 4);
  }
});

// 回读时位置已变化说明用户刚刚移动过此节点。远端更新和删除都应让本机变更留待下轮处理。
test('同步写回期间的跨目录移动不会被改名或删除覆盖', async () => {
  for (const remove of [false,true]) {
    const {sync, saved, api, nodes, remote, deleted} = fixture();
    await sync.sync({firstConfirmed:true});
    const id = saved.bookmarkMapping['3'];
    if (remove) {
      remote.delete(id);
      deleted.add(id);
    } else remote.get(id).title = '远端改名';
    const get = api.bookmarks.get;
    api.bookmarks.get = async key => {
      await api.bookmarks.move('3', {parentId:'2',index:0});
      return get(key);
    };
    await sync.sync();
    assert.equal(nodes.get('3')?.parentId, '2');
    assert.equal(nodes.get('3').title, '本地收藏');
    assert.equal(JSON.parse(saved.bookmarkBaseline[id]).title, '本地收藏');
    api.bookmarks.get = get;
    await sync.sync();
    assert.equal(remote.get(id).parentID, saved.bookmarkMapping['2']);
  }
});

// 浏览器拒绝删除应向用户报错，只有非空目录可留到下一轮处理。
test('删除权限错误不报告成功，重试按原身份删除', async () => {
  const {sync, saved, api, nodes, remote, deleted} = fixture();
  await sync.sync({firstConfirmed:true});
  const id = saved.bookmarkMapping['3'];
  remote.delete(id);
  deleted.add(id.toUpperCase());
  const remove = api.bookmarks.remove;
  api.bookmarks.remove = async () => { throw new Error('拒绝删除'); };
  await assert.rejects(sync.sync(), /拒绝删除/);
  assert.equal(saved.bookmarkMapping['3'], id);
  assert.match(saved.bookmarkLastError, /拒绝删除/);
  api.bookmarks.remove = remove;
  await sync.sync();
  assert.ok(!nodes.has('3'));
});

// 前一个新增已在浏览器落地时，后一个新增失败不能让重试给已落地书签分配新身份。
test('批量新增中途失败后重试不重复创建，也不提前确认整批基线', async () => {
  const {sync, saved, api, nodes, remote} = fixture();
  await sync.sync({firstConfirmed:true});
  const template = remote.get(saved.bookmarkMapping['3']);
  const first = crypto.randomUUID(), last = crypto.randomUUID();
  remote.set(first,{...template,id:first,title:'第一项',order:1});
  remote.set(last,{...template,id:last,title:'第二项',order:2});
  const create = api.bookmarks.create;
  api.bookmarks.create = async value => {
    if (value.title === '第二项') throw new Error('创建中断');
    return create(value);
  };
  await assert.rejects(sync.sync(), /创建中断/);
  const created = [...nodes.values()].find(node => node.title === '第一项');
  assert.equal(saved.bookmarkMapping[created.id], first);
  assert.equal(saved.bookmarkBaseline[last], undefined);
  api.bookmarks.create = create;
  await sync.sync();
  assert.equal([...nodes.values()].filter(node => node.url).length, 3);
  assert.equal(remote.size, 5);
});

// 如果存储本身也失败，必须告知身份尚未持久化，以免误以为可以无条件重试。
test('批量新增后保存映射失败给出核对提示', async () => {
  const {sync, saved, api, remote} = fixture();
  await sync.sync({firstConfirmed:true});
  const id = crypto.randomUUID();
  remote.set(id,{...remote.get(saved.bookmarkMapping['3']),id,title:'已写入',order:1});
  api.storage.local.set = async () => { throw new Error('存储配额不足'); };
  await assert.rejects(sync.sync(), /映射未保存/);
  assert.equal(saved.bookmarkBaseline[id], undefined);
});

function directory(parentID, order) {
  return {id:crypto.randomUUID(),kind:'folder',title:'目录'+order,parentID,order,urls:[]};
}

// 父项排序值可以比子项大，目录深度不应受到匹配轮数限制。
test('一次同步接收超过 64 层的逆序目录', async () => {
  const {sync, saved, nodes, remote} = fixture();
  await sync.sync({firstConfirmed:true});
  let parent = saved.bookmarkMapping['1'];
  for (let depth=80; depth>0; depth--) {
    const item = directory(parent,depth);
    remote.set(item.id,item);
    parent = item.id;
  }
  await sync.sync();
  const byID = new Map(Object.entries(saved.bookmarkMapping).map(([k,v]) => [v,k]));
  let browserID = byID.get(parent);
  for (let i=0; i<80; i++) browserID = nodes.get(browserID).parentId;
  assert.equal(browserID, '1');
});

// 翻转父子关系必须先把新父项移出原子树，浏览器拒绝临时形成的环。
test('已有父子目录互换时先移动新父目录', async () => {
  const {sync, saved, nodes, remote} = fixture();
  nodes.set('4',{id:'4',parentId:'1',index:1,title:'原父目录'});
  nodes.set('5',{id:'5',parentId:'4',index:0,title:'原子目录'});
  await sync.sync({firstConfirmed:true});
  const outer = remote.get(saved.bookmarkMapping['4']), inner = remote.get(saved.bookmarkMapping['5']);
  outer.parentID = inner.id;
  outer.order = 0;
  inner.parentID = saved.bookmarkMapping['1'];
  inner.order = 1;
  await sync.sync();
  assert.equal(nodes.get('5').parentId, '1');
  assert.equal(nodes.get('4').parentId, '5');
});

// 环和孤儿都需要可访问的落点，仍可确定的下层关系必须保留。
test('环形目录和缺失父目录只修复断点，保留子树', async () => {
  const {sync, saved, nodes, remote} = fixture();
  await sync.sync({firstConfirmed:true});
  const a = directory(null,2), b = directory(a.id,1), c = directory(b.id,0);
  a.parentID = b.id;
  const orphan = directory(crypto.randomUUID(),3), child = directory(orphan.id,0);
  for (const item of [a,b,c,orphan,child]) remote.set(item.id,item);
  await sync.sync();
  const byID = new Map(Object.entries(saved.bookmarkMapping).map(([k,v]) => [v,k]));
  const parent = item => nodes.get(byID.get(item.id)).parentId;
  assert.equal(parent(c), byID.get(b.id));
  assert.equal(parent(orphan), '1');
  assert.equal(parent(child), byID.get(orphan.id));
  assert.equal([parent(a),parent(b)].filter(key => key === '1').length, 1);
});

// 用调用次数验证稳定开销，不依赖机器计时。修改一项时仍需回读并发核对该项。
test('千条书签无变化时不逐项回读，单条改名只核对该项', async () => {
  const {sync, api, nodes, saved, remote} = fixture();
  for (let i=1; i<1000; i++) {
    const id = String(100+i);
    nodes.set(id,{id,parentId:'1',index:i,title:'书签'+i,url:'https://example.invalid/'+i});
  }
  await sync.sync({firstConfirmed:true});
  const reads = [], get = api.bookmarks.get, set = api.storage.local.set;
  let baselineWrites = 0;
  api.bookmarks.get = id => { reads.push(id); return get(id); };
  api.storage.local.set = data => {
    if (data.bookmarkBaseline) baselineWrites++;
    return set(data);
  };
  await sync.sync();
  assert.equal(reads.length, 0);
  assert.equal(baselineWrites, 0);
  remote.get(saved.bookmarkMapping['812']).title = '仅改此项';
  await sync.sync();
  assert.deepEqual(reads, ['812']);
  assert.equal(baselineWrites, 1);
  assert.equal(nodes.get('812').title, '仅改此项');
});

// 移动同级节点会让原来位置正确的节点偏移，不能一直用写入前的索引判断。
test('同级重新排序后重新核对受影响的节点', async () => {
  const {sync, api, nodes, saved, remote} = fixture();
  nodes.set('4',{id:'4',parentId:'1',index:1,title:'中间'});
  nodes.set('5',{id:'5',parentId:'1',index:2,title:'末尾'});
  await sync.sync({firstConfirmed:true});
  remote.get(saved.bookmarkMapping['5']).order = 0;
  remote.get(saved.bookmarkMapping['3']).order = 2;
  await sync.sync();
  assert.deepEqual((await api.bookmarks.getChildren('1')).map(n => n.id), ['5','4','3']);
});

// 保险库的排序值可以不连续；本机展示位置需要跳过分隔线，且不能在下一轮反写稀疏排序。
test('稀疏排序保留分隔线位置，不产生虚假的本地排序修改', async () => {
  const {sync, saved, api, nodes, remote} = fixture();
  nodes.set('4',{id:'4',parentId:'1',index:1,type:'separator'});
  nodes.set('5',{id:'5',parentId:'1',index:2,title:'目录'});
  await sync.sync({firstConfirmed:true});
  const first = saved.bookmarkMapping['3'], second = saved.bookmarkMapping['5'];
  remote.get(first).order = 100;
  remote.get(second).order = 300;
  await sync.sync();
  await sync.sync();
  assert.deepEqual((await api.bookmarks.getChildren('1')).map(n => n.id), ['3','4','5']);
  assert.equal(remote.get(first).order, 100);
  assert.equal(remote.get(second).order, 300);
});

// 系统根不接受网址，即使浏览器本身已存在该根也不能静默确认损坏的清单。
test('系统根类型异常时不确认本轮写回', async () => {
  const {sync, saved, remote} = fixture();
  await sync.sync({firstConfirmed:true});
  const root = remote.get(saved.bookmarkMapping['1']);
  root.kind = 'bookmark';
  root.urls = ['https://example.invalid/wrong'];
  await assert.rejects(sync.sync(), /内置目录类型无效/);
  assert.equal(JSON.parse(saved.bookmarkBaseline[root.id]).kind, 'folder');
});
