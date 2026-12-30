// 直连扩展的合成保险库。只模拟书签修订和映射页，不连接网络或读取用户配置。
import assert from 'node:assert/strict';
import test from 'node:test';
import {webcrypto} from 'node:crypto';
import {bookmarkCheckpoint, remoteBookmarks} from '../extensions/browser/remote-bookmarks.mjs';
import {canonical} from '../extensions/browser/policy.mjs';
import {RemoteVault} from '../extensions/browser/remote-vault.mjs';

if (!globalThis.crypto) globalThis.crypto = webcrypto;

const toolbar = '62b3a4bb-4826-4856-8fb2-cff155b7d801';
function folder(parentID = toolbar) {
  return {id:crypto.randomUUID(), kind:'folder', title:'目录', order:0, parentID, urls:[]};
}

function bookVault(items) {
  const entries = new Map(items.map(item => [item.id, {item, deleted:false}]));
  const reads = [];
  return {
    reads,
    async list() {
      return Array.from(entries.values(), ({item, deleted}) => ({
        ...item, parent:item.parentID, url:item.urls[0], deleted
      }));
    },
    async record(_, id) {
      reads.push(id);
      return entries.get(id);
    },
    revise(item, _, deleted) { return {item, deleted}; },
    async commit(_, revisions) {
      for (const revision of revisions) entries.set(revision.item.id, revision);
    }
  };
}

// 删除保护按本次合并后的父子关系计算，既不吞掉移入项，也不阻止删除已移空的目录。
test('直连同步按移入、移出和新建后的状态保护整条目录链', async () => {
  const outer = folder(), inner = folder(outer.id), entry = folder();
  const moved = {...entry, parentID:inner.id};
  const apply = (initial, update) => remoteBookmarks(bookVault([outer, inner, ...initial]), {
    command:'bookmarks.apply', items:[update], deleted:[outer.id, inner.id]
  });
  for (const initial of [[], [entry]]) {
    const result = await apply(initial, moved);
    assert.deepEqual(result.deleted, []);
    assert.equal(result.items.find(row => row.id === entry.id).parentID, inner.id);
  }
  assert.deepEqual(new Set((await apply([moved], entry)).deleted), new Set([inner.id, outer.id]));
});

// 浏览器只改标题时，另一端已移动的目录关系仍决定能否删除。
test('直连同步按字段合并后再判断删除，跳过已有系统根的正文读取', async () => {
  const parent = folder(), entry = folder(), moved = {...entry, parentID:parent.id};
  const root = {...folder(null), id:toolbar};
  const vault = bookVault([root, parent, moved]);
  const result = await remoteBookmarks(vault, {
    command:'bookmarks.apply', items:[root, {...entry, title:'改名'}], deleted:[parent.id],
    baselines:{[entry.id]:JSON.parse(canonical(entry))}
  });
  assert.deepEqual(result.deleted, []);
  assert.deepEqual(vault.reads, [entry.id]);
});
