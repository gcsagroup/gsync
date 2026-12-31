// 在内存中测试扩展设置页确认范围，浏览器权限与原生消息均由替身提供。
import test from 'node:test';
import assert from 'node:assert/strict';

async function settings(t) {
  const controls = {};
  const saved = {};
  const sites = {vaultID:'A', pages:{'https://site.example':'https://site.example/done'}};
  globalThis.document = {getElementById:id => controls[id] ??= {}};
  globalThis.browser = {
    storage:{local:{
      get:async () => structuredClone(saved),
      set:async values => Object.assign(saved, structuredClone(values)),
      remove:async keys => keys.forEach(key => delete saved[key])
    }},
    permissions:{contains:async () => true},
    scripting:{getRegisteredContentScripts:async () => [], registerContentScripts:async () => {}},
    runtime:{sendMessage:async () => ({ok:true, payload:structuredClone(sites)})}
  };
  t.after(() => { delete globalThis.document; delete globalThis.browser; });
  await import('../extensions/browser/options.mjs?' + encodeURIComponent(t.name));
  return {controls, saved, sites};
}

test('重新读取失败或切换连接后旧提议不可用', async t => {
  const {controls} = await settings(t);
  await controls.readSave.onclick();
  assert.equal(controls.enableSave.disabled, false);
  browser.runtime.sendMessage = async () => ({ok:false,error:'未连接'});
  await controls.readSave.onclick();
  assert.equal(controls.enableSave.disabled, true);
  const late = Promise.withResolvers();
  browser.runtime.sendMessage = async ({action}) => action === 'saveSites' ? late.promise : {ok:true};
  const reading = controls.readSave.onclick();
  await controls.local.onclick();
  late.resolve({ok:true,payload:{vaultID:'B',pages:{}}});
  await reading;
  assert.equal(controls.enableSave.disabled, true);
});

test('地址或库身份改变都必须重新确认，成功后可以撤销', async t => {
  const {controls, saved, sites} = await settings(t);
  await controls.readSave.onclick();
  sites.vaultID = 'B';
  await controls.enableSave.onclick();
  assert.equal(saved.saveVault, undefined);
  await controls.readSave.onclick();
  sites.pages['https://site.example'] += '/new';
  await controls.enableSave.onclick();
  assert.equal(saved.savePages, undefined);
  await controls.readSave.onclick();
  await controls.enableSave.onclick();
  assert.deepEqual(saved.savePages, sites.pages);
  assert.equal(saved.saveVault, 'B');
  assert.equal(controls.enableSave.disabled, true);
  await controls.disableSave.onclick();
  assert.deepEqual(saved, {});
});

test('等待网站授权时撤销，迟到的授权不再开启自动保存', async t => {
  const {controls, saved} = await settings(t);
  const permission = Promise.withResolvers();
  browser.permissions.contains = () => permission.promise;
  await controls.readSave.onclick();
  const enabling = controls.enableSave.onclick();
  await controls.disableSave.onclick();
  permission.resolve(true);
  await enabling;
  assert.deepEqual(saved, {});
});
