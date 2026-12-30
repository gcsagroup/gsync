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
