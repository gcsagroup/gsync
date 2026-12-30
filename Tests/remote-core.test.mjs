// 用内存样本验证直连客户端与 Java、C++ 共用的值协议，不请求真实服务。
import assert from 'node:assert/strict';
import test from 'node:test';
import {webcrypto} from 'node:crypto';
import {RemoteLookup} from '../extensions/browser/remote-lookup.mjs';
import {decodeValue, encodeValue} from '../extensions/browser/vault-wire.mjs';

if (!globalThis.crypto) globalThis.crypto = webcrypto;

test('文本与键按原始标量回读，二进制不受 UTF-8 检查影响', () => {
  const row = {key: '😀', '\uFEFFkey': '\uFEFF正文', data: Uint8Array.of(255)};
  assert.deepEqual({...decodeValue(encodeValue(row))}, row);
  for (const bad of ['\ud800', '\udfff']) {
    assert.throws(() => encodeValue(bad));
    assert.throws(() => encodeValue({[bad]: 1}));
  }
  assert.throws(() => decodeValue(Uint8Array.of(10, 2, 192, 128)));
  assert.deepEqual([...encodeValue({a: false})], [58, 9, 10, 7, 10, 1, 97, 18, 2, 32, 0]);
});

test('根容器计入节点预算，字段头计入大小，超限后停止读取', () => {
  const rows = Array(99999).fill(false);
  assert.equal(decodeValue(encodeValue(rows)).length, rows.length);
  assert.throws(() => encodeValue([rows]));
  rows.push(false);
  assert.throws(() => encodeValue(rows));
  const limit = 2 * 1024 * 1024;
  assert.equal(encodeValue(new Uint8Array(limit - 4)).length, limit);
  assert.throws(() => encodeValue(new Uint8Array(limit - 3)));
  const block = new Uint8Array(limit / 2);
  const large = [block, block];
  let reached = false;
  Object.defineProperty(large, 2, {get() { reached = true; return null; }});
  assert.throws(() => encodeValue(large));
  assert.equal(reached, false);
});

// 用不可变块模拟发布和重新打开，空引用必须在访问后端之前被暂存页拦截。
test('索引查询可读未发布的分裂页，只读与重复提交均不生成新块', async () => {
  const blocks = new Map(), roots = {};
  let reads = 0, fail = true;
  const vault = {
    async block(ref) {
      assert.ok(blocks.has(ref));
      reads++;
      return structuredClone(blocks.get(ref));
    },
    async put(value, kind) {
      if (fail && kind.startsWith('group/')) throw Error('模拟中断');
      const ref = String(blocks.size);
      blocks.set(ref, structuredClone(value));
      return ref;
    }
  };
  const index = new RemoteLookup(vault, roots);
  const rows = Array.from({length:51}, (_, order) => ({
    id:String(order), order, kind:'bookmark', title:'测试', parent:'root', url:'', username:'', deleted:false
  }));
  for (const row of rows) await index.replace(true, null, row);
  assert.deepEqual((await index.query('d/root', rows[22], 3)).map(r => r.order), [23,24,25]);
  assert.equal(reads, 0);
  await assert.rejects(index.flush(), /模拟中断/);
  fail = false;
  await index.flush();
  const size = blocks.size;
  await index.flush();
  const reopened = new RemoteLookup(vault, roots);
  assert.deepEqual(await reopened.query('d/root', null, 0), []);
  assert.equal(reads, 0);
  assert.equal((await reopened.query('d/root', rows[49], 1))[0].order, 50);
  assert.equal(reads, 3);
  await reopened.flush();
  assert.equal(blocks.size, size);
  for (const row of rows) await reopened.replace(true, row, {...row, deleted:true});
  assert.deepEqual(await reopened.query('d/root', null, Infinity), []);
  await reopened.flush();
  assert.deepEqual(roots, {});
});
