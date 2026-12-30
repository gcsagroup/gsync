// 用内存样本验证直连客户端与 Java、C++ 共用的值协议，不请求真实服务。
import assert from 'node:assert/strict';
import test from 'node:test';
import {decodeValue, encodeValue} from '../extensions/browser/vault-wire.mjs';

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
