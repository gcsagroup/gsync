// 只使用模拟的扩展存储与解锁句柄，控制设置写入和服务器返回的先后顺序。
import test from 'node:test';
import assert from 'node:assert/strict';
import {connectionState} from '../extensions/browser/connection-state.mjs';

function fixture(beforeWrite = async () => {}, beforeOpen = async () => {}) {
  const saved = {}, opened = [];
  const storage = {
    session:{async clear() {}},
    local:{
      async get() { return {...saved}; },
      async set(settings) { await beforeWrite(settings); Object.assign(saved, settings); }
    }
  };
  const state = connectionState(storage, async (address, profile) => {
    const session = {vault:{url:new URL(address)}, profile, closes:0, close() { this.closes++; }};
    opened.push(session);
    await beforeOpen();
    return session;
  });
  return {state, saved, opened};
}

test('写入地址失败时不公开解锁实例，重试仍使用同一浏览器身份', async () => {
  let fail = true;
  const {state, opened, saved} = fixture(async change => {
    if (change.remoteAddress && fail) throw new Error('存储已满');
  });
  await assert.rejects(state.change('unlockRemote', 'https://one.invalid'), /存储已满/);
  assert.equal(opened[0].closes, 1);
  assert.equal(state.current, undefined);
  fail = false;
  await state.change('unlockRemote', 'https://two.invalid');
  assert.equal(state.current.profile, opened[0].profile);
  assert.equal(saved.remoteAddress, 'https://two.invalid/');
  assert.throws(() => state.enable(opened[0]), /切换/);
  await state.enable(opened[1]);
  assert.equal(saved.remoteEnabled, true);
});

test('锁定不等待网络，旧解锁迟到时销毁且不保存旧地址', async () => {
  const started = Promise.withResolvers(), resume = Promise.withResolvers();
  const {state, opened, saved} = fixture(undefined, async () => {
    started.resolve();
    await resume.promise;
  });
  const opening = state.change('unlockRemote', 'https://one.invalid');
  await started.promise;
  await state.change('lockRemote');
  resume.resolve();
  await assert.rejects(opening, /切换/);
  assert.equal(state.current, undefined);
  assert.equal(opened[0].closes, 1);
  assert.equal(saved.remoteAddress, undefined);
});

test('切回本机时在途设置写入不能恢复旧的自动同步开关', async () => {
  const saving = Promise.withResolvers(), release = Promise.withResolvers();
  const {state, saved, opened} = fixture(async change => {
    if (change.remoteEnabled) { saving.resolve(); await release.promise; }
  });
  await state.change('unlockRemote', 'https://one.invalid');
  const enabling = state.enable(state.current);
  await saving.promise;
  const switching = state.change('useLocal');
  assert.equal(state.current, undefined);
  release.resolve();
  await assert.rejects(enabling, /切换/);
  await switching;
  assert.equal(saved.connectionMode, 'local');
  assert.equal(saved.remoteEnabled, false);
  assert.equal(opened[0].closes, 1);
});
