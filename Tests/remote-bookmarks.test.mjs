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

// 映射分页沿用真实保存逻辑分配的槽号。每次读取返回副本，便于模拟中断和外部提交。
function checkpointVault() {
  const blocks = new Map();
  return {
    root:{generation:0, clients:{}}, tag:'"fixture"',
    async refresh() {},
    async writable() {},
    async block(hash) { return structuredClone(blocks.get(hash)); },
    async put(data) {
      const hash = crypto.randomUUID();
      blocks.set(hash, structuredClone(data));
      return hash;
    },
    async publishManifest(next) {
      this.root = next;
      this.root.generation++;
      return true;
    }
  };
}

// 删除事件与定时同步可能同时触发首次加载。失败不可发布半份映射或污染下一次重试。
test('映射加载合并并发读取，失败后可用新版清单完整重试', async () => {
  const vault = checkpointVault(), profile = crypto.randomUUID();
  const old = await vault.put({'m/1':crypto.randomUUID()});
  vault.root.clients[profile] = {aa:old, bb:'missing'};
  const checkpoint = bookmarkCheckpoint(vault, profile);
  const block = vault.block;
  let reads = 0;
  vault.block = async hash => {
    reads++;
    if (hash === 'missing') throw new Error('读取中断');
    return block(hash);
  };
  const results = await Promise.allSettled([checkpoint.load(), checkpoint.load()]);
  assert.ok(results.every(r => r.status === 'rejected' && /读取中断/.test(r.reason.message)));
  assert.deepEqual(await checkpoint.memory.get('bookmarkMapping'), {});
  assert.equal(reads, 2);
  vault.root.clients[profile] = {};
  await checkpoint.load();
  await checkpoint.save();
  assert.equal(vault.root.generation, 0);
});

// 大配置允许并行下载，但要限制同时在途的请求，完成后保留会话中的修改。
test('映射加载限制并发页数且只初始化一次', async () => {
  const vault = checkpointVault(), profile = crypto.randomUUID();
  const pages = vault.root.clients[profile] = {};
  for (let i=0; i<9; i++) pages['0'+i] = await vault.put({['m/'+i]:crypto.randomUUID()});
  const block = vault.block;
  let active = 0, peak = 0, reads = 0;
  vault.block = async hash => {
    reads++;
    peak = Math.max(peak, ++active);
    const value = await block(hash);
    active--;
    return value;
  };
  const checkpoint = bookmarkCheckpoint(vault, profile);
  await checkpoint.load();
  assert.equal(peak, 4);
  assert.equal(Object.keys((await checkpoint.memory.get('bookmarkMapping')).bookmarkMapping).length, 9);
  await checkpoint.memory.set({bookmarkMapping:{}});
  await checkpoint.load();
  assert.equal(reads, 9);
  assert.deepEqual(await checkpoint.memory.get('bookmarkMapping'), {bookmarkMapping:{}});
});

// 同一配置的映射和字段基线必须来自同一次保存，不能只检查自己写到的槽。
test('映射保存拒绝同一配置的跨页冲突，保留其他配置的并发修改', async () => {
  const vault = checkpointVault(), profile = crypto.randomUUID(), other = crypto.randomUUID();
  const one = bookmarkCheckpoint(vault, profile), two = bookmarkCheckpoint(vault, profile);
  await Promise.all([one.load(), two.load()]);
  // 固定编号和身份分别落在不同槽，避免随机碰撞掩盖跨页冲突。
  const mapping = {'42':toolbar};
  await one.memory.set({bookmarkMapping:mapping});
  vault.root.clients[other] = {aa:'elsewhere'};
  await one.save();
  assert.deepEqual(vault.root.clients[other], {aa:'elsewhere'});
  await two.memory.set({bookmarkBaseline:{[mapping['42']]:canonical(folder())}});
  await assert.rejects(two.save(), /映射已变化/);
  assert.equal(vault.root.generation, 1);
});

// 条件提交重试只更新清单；映射不变时不写页，删除最后一个键时移除空页。
test('映射保存重试复用已上传页，未确认前不推进基线', async () => {
  const vault = checkpointVault(), profile = crypto.randomUUID();
  const checkpoint = bookmarkCheckpoint(vault, profile);
  await checkpoint.load();
  await checkpoint.memory.set({bookmarkMapping:{'42':toolbar}});
  const put = vault.put, publish = vault.publishManifest.bind(vault);
  let uploads = 0, attempts = 0;
  vault.put = data => { uploads++; return put(data); };
  vault.publishManifest = next => ++attempts === 1 ? false : publish(next);
  await checkpoint.save();
  await checkpoint.save();
  assert.equal(uploads, 1);
  assert.equal(attempts, 2);
  const restored = bookmarkCheckpoint(vault, profile);
  await restored.load();
  assert.deepEqual((await restored.memory.get('bookmarkMapping')).bookmarkMapping, {'42':toolbar});
  await restored.memory.set({bookmarkMapping:{}});
  await restored.save();
  assert.deepEqual(vault.root.clients[profile], {});
});

// 后台读取凭据也会刷新同一个会话。旧清单不得借用新版本的条件标签通过服务器核对。
test('生成清单历史期间的并发刷新不能改变提交绑定的版本', async () => {
  const vault = new RemoteVault();
  const base = vault.root = {generation:3};
  vault.tag = '"before"';
  vault.id = crypto.randomUUID();
  vault.salt = new Uint8Array(32);
  vault.put = async value => {
    assert.equal(value, base);
    vault.root = {generation:4};
    vault.tag = '"after"';
    return 'history';
  };
  vault.seal = async () => new Uint8Array(32);
  const conditions = [];
  vault.request = async (_method, _name, _body, headers) => {
    conditions.push(headers['If-Match']);
    return {status:412};
  };
  assert.equal(await vault.publishManifest({...base}, crypto.randomUUID(), base), false);
  assert.deepEqual(conditions, ['"before"']);
  // 构建候选页期间已经切换版本时，不再发送过期的请求。
  assert.equal(await vault.publishManifest({...base}, crypto.randomUUID(), base), false);
  assert.equal(conditions.length, 1);
  assert.equal(vault.tag, '"after"');
});

// 网络中断时只接受基准版本之后的操作回执，不能把旧历史当成本次发布成功。
test('清单提交丢失回执时按原始代数限制历史回查', async () => {
  const vault = new RemoteVault(), operation = crypto.randomUUID();
  vault.id = crypto.randomUUID();
  vault.salt = new Uint8Array(32);
  vault.put = async () => 'history';
  vault.seal = async () => new Uint8Array(32);
  vault.request = async () => { throw new Error('回执丢失'); };
  vault.refresh = async () => { vault.root = {generation:5, previous:'proof'}; };
  for (const generation of [4, 3]) {
    const base = vault.root = {generation:3};
    vault.tag = '"before"';
    vault.block = async () => ({generation, operation});
    const publication = vault.publishManifest({...base}, operation, base);
    if (generation === 4) assert.equal(await publication, true);
    else await assert.rejects(publication, /保存结果待确认/);
  }
});
