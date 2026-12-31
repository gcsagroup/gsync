// 用独立弹窗和延迟回执模拟用户连点、配对变化和后台异常，无浏览器存储或原生通信。
import test from 'node:test';
import assert from 'node:assert/strict';

async function popup(t) {
  const initial = Promise.withResolvers();
  const nodes = {token:{value:''}, preview:{}, merge:{disabled:true}, status:{}};
  const calls = [];
  const saved = {pairingToken:'synthetic'};
  globalThis.document = {getElementById:id => nodes[id]};
  globalThis.browser = {
    storage:{local:{get:key => Array.isArray(key) ? initial.promise : {...saved}}},
    runtime:{sendMessage:async ({action}) => {
      calls.push(action);
      return {payload:{localCount:3, remoteCount:5, message:'已完成'}};
    }}
  };
  t.after(() => { delete globalThis.document; delete globalThis.browser; });
  await import('../extensions/bookmarks-only/popup.mjs?' + encodeURIComponent(t.name));
  return {...nodes, initial, calls, saved};
}

test('初始状态迟到和重复点击不能覆盖预览或重复合并', async t => {
  const ui = await popup(t);
  await Promise.all([ui.preview.onclick(), ui.preview.onclick()]);
  ui.initial.resolve({bookmarkLastError:'早先失败'});
  await ui.initial.promise;
  assert.match(ui.status.textContent, /3 条.*5 条/);
  assert.equal(ui.merge.disabled, false);
  await Promise.all([ui.merge.onclick(), ui.merge.onclick()]);
  assert.deepEqual(ui.calls, ['preview','merge']);
  assert.equal(ui.merge.disabled, true);
  assert.equal(ui.status.textContent, '已完成');
});

test('编辑或更换配对、后台失败后必须重新预览', async t => {
  const ui = await popup(t);
  await ui.preview.onclick();
  ui.token.oninput();
  assert.equal(ui.merge.disabled, true);
  await ui.preview.onclick();
  ui.saved.pairingToken = 'changed';
  await ui.merge.onclick();
  assert.deepEqual(ui.calls, ['preview','preview']);
  assert.match(ui.status.textContent, /重新预览/);
  browser.runtime.sendMessage = async () => ({error:'预览失败'});
  await ui.preview.onclick();
  assert.equal(ui.status.textContent, '预览失败');
  assert.equal(ui.merge.disabled, true);
  assert.equal(ui.preview.disabled, false);
});
