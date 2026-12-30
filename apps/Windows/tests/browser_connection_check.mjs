// 运行真实打包的扩展后台。合成浏览器和加密宿主验证安装事件、首次合并、重启凭据和失败重试。
import assert from 'node:assert/strict';
import {randomBytes, webcrypto} from 'node:crypto';
import {pathToFileURL} from 'node:url';
import {join} from 'node:path';
import {setTimeout as pause} from 'node:timers/promises';

if (!globalThis.crypto) globalThis.crypto = webcrypto;
const [directory, channel] = process.argv.slice(2);
const moduleURL = name => pathToFileURL(join(directory, name)).href;
const {encrypt} = await import(moduleURL('crypto.mjs'));
const {BrowserConnection} = await import(moduleURL('connection.mjs'));
const key = () => randomBytes(32).toString('base64');
const invitation = key(), token = key(), commands = [], saved = {};
let failReply = false, attempts = 0;
let remoteItems = [];
const storage = {
  async get(keys) { return Object.fromEntries([keys].flat().map(k => [k, saved[k]])); },
  async set(updates) { Object.assign(saved, structuredClone(updates)); },
  async remove(keys) { for (const k of [keys].flat()) delete saved[k]; },
};
function event() {
  return {addListener(callback) { this.callback = callback; }};
}
const prefix = 'chrome-extension://test-only/';
const runtime = {id: 'test-only', getURL: name => prefix + name, onInstalled: event(), onStartup: event(), onMessage: event(),
  async sendNativeMessage(host, wire) {
    assert.equal(host, 'com.gcsa.gsync.' + channel);
    assert.equal(wire.channel, channel);
    const secret = wire.enroll ? invitation : token;
    const aes = await crypto.subtle.importKey('raw', Buffer.from(secret, 'base64'), 'AES-GCM', false, ['decrypt']);
    const bytes = Buffer.from(wire.sealed, 'base64');
    const aad = Buffer.from(['PBsync-bridge', 1, 'req', wire.id, wire.issuedAt].join('|'));
    const clear = await crypto.subtle.decrypt({name:'AES-GCM', iv:bytes.subarray(0,12), additionalData:aad}, aes, bytes.subarray(12));
    const request = JSON.parse(new TextDecoder().decode(clear));
    assert.equal(request.installationId, saved.installationId);
    commands.push(request.command);
    if (wire.enroll) {
      attempts++;
      assert.equal(request.command, 'browser.enroll');
      if (failReply) return {error:'合成的宿主响应中断'};
      return encrypt({ok:true, payload:{token}}, invitation, wire);
    }
    if (request.command === 'bookmarks.apply') {
      // 首次合并上传已有书签；重连没有新增时提交空增量，并读回同一份远端快照。
      if (!remoteItems.length) assert(request.items.some(item => item.title === '浏览器已有书签'));
      if (request.items.length) remoteItems = request.items;
      assert(saved.bookmarkRecoverySnapshot.some(item => item.title === '浏览器已有书签'));
    }
    return encrypt({ok:true, payload:{items:remoteItems, deleted:[]}}, token, wire);
  }};
const leaf = {id:'42', parentId:'1', index:0, title:'浏览器已有书签', url:'https://example.invalid/'};
globalThis.browser = {runtime, storage:{local:storage}, alarms:{create(){}, onAlarm:event()},
  action:{async setBadgeText() {}}, bookmarks:{onRemoved:event(),
    async getTree() { return [{children:[{id:'1', title:'工具栏', children:[leaf]}]}]; },
    async get() { return [leaf]; }
  }};
globalThis.fetch = async url => {
  assert.equal(url, prefix + 'invitation.json');
  return {ok:true, async json() { return {invitation}; }};
};
await import(moduleURL('background.mjs'));
// 未经当前配置的安装事件或弹窗操作，不得在后台占用邀请。
const connection = new BrowserConnection(browser, channel, async () => ({invitation}));
await assert.rejects(connection.pair(), /Gsync/);
assert.equal(attempts, 0);
failReply = true;
await assert.rejects(connection.pair(true), /中断/);
assert(!saved.pairingToken);
const claimant = saved.installationId;
failReply = false;
await runtime.onInstalled.callback({reason:'install'});
for (let i = 0; i < 100 && !commands.includes('browser.synced'); ++i) await pause(50);
assert.equal(saved.bookmarkLastError, '');
assert.equal(saved.installationId, claimant);
assert.equal(saved.pairingToken, token);
assert(saved.bookmarkConnected);
assert.deepEqual(commands, ['browser.enroll', 'browser.enroll', 'bookmarks.pull', 'bookmarks.apply', 'browser.synced']);
// 重建后台连接后日常同步复用持久凭据，不再读取邀请。
const resumed = new BrowserConnection(browser, channel, async () => { throw new Error('不应读取邀请'); });
await resumed.pair();
await resumed.request({command:'bookmarks.pull'});
assert.equal(attempts, 2);

// 已配对的配置自动同步时发送认证回执，不读取本轮邀请或重新配对。
const before = commands.length;
browser.alarms.onAlarm.callback({name:'pbsync-windows-bookmarks'});
for (let i = 0; i < 100 && !commands.slice(before).includes('browser.synced'); ++i) await pause(50);
assert.deepEqual(commands.slice(before), ['bookmarks.apply', 'browser.synced']);
assert.equal(attempts, 2);

// 外部网页、旧直连地址及仅打开弹窗均不能领取邀请。只允许当前扩展弹窗的手动同步。
const popup = {id:runtime.id, url:runtime.getURL('popup.html')};
const message = action => new Promise(resolve => {
  assert.equal(runtime.onMessage.callback({action}, popup, resolve), true);
});
for (const url of ['https://example.invalid/', popup.url + '#connect'])
  assert.equal(runtime.onMessage.callback({action:'sync'}, {...popup, url}, () => {}), false);
assert.equal((await message('state')).payload.mode, 'local');
assert.match((await message('connect')).error, /操作无效/);
assert.equal(attempts, 2);
assert.deepEqual(await message('sync'), {ok:true});
assert.equal(attempts, 3);
assert.deepEqual(commands.slice(-3), ['browser.enroll','bookmarks.apply','browser.synced']);
if (channel === 'firefox') {
  // 重启后重新临时加载，仍可复用原书签映射，但须重新领取此次安装的邀请。
  await runtime.onInstalled.callback({reason:'install'});
  for (let i = 0; i < 100 && saved.installRetryUntil; ++i) await pause(50);
  assert.equal(saved.installRetryUntil, undefined);
  assert.equal(attempts, 4);
  assert.deepEqual(commands.slice(-3), ['browser.enroll','bookmarks.apply','browser.synced']);
}

// 用合成直连实例验证存储失败和锁定竞态，绝不打开真实服务器或读取用户配置。
const {RemoteVault} = await import(moduleURL('remote-vault.mjs'));
let opened = 0, closed = 0;
RemoteVault.open = async () => {
  ++opened;
  return {url:new URL('https://example.invalid/'), close() { ++closed; }};
};
const originalSet = storage.set;
storage.set = async () => { throw new Error('模拟存储失败'); };
assert.match((await message('unlockRemote')).error, /存储失败/);
assert.deepEqual((await message('state')).payload, {mode:'local', unlocked:false});
assert.equal(closed, 1);

// 持久化尚未完成时，弹窗必须看不到新会话。迟到的完成通知不能解除用户主动锁定。
let finishSave, beganSave;
const saving = new Promise(resolve => { beganSave = resolve; });
storage.set = async values => {
  await originalSet(values);
  beganSave();
  await new Promise(resolve => { finishSave = resolve; });
};
const pendingUnlock = message('unlockRemote');
await saving;
assert.deepEqual((await message('state')).payload, {mode:'webdav', unlocked:false});
assert.deepEqual(await message('lockRemote'), {ok:true});
finishSave();
assert.match((await pendingUnlock).error, /取消/);
assert.equal(closed, 2);
assert.equal((await message('state')).payload.unlocked, false);

storage.set = originalSet;
assert.deepEqual(await message('unlockRemote'), {ok:true});
assert.equal((await message('state')).payload.unlocked, true);
assert.equal(saved.installationId, claimant);
assert.equal(saved.remoteBookmarksEnabled, false);
await message('local');
assert.equal(opened, 3);
assert.equal(closed, opened);
