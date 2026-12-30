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
