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
    assert.equal(host, 'com.gcsa.pbsync.' + channel);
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
await assert.rejects(connection.pair(), /PB Sync/);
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

// 一键重连要消费新的有效邀请；已配对或其他页面发来的消息都不能冒充本轮安装成功。
await assert.rejects(resumed.pair(true, true), /不应读取邀请/);
if (channel !== 'firefox') {
  const connect = (sender, reply) => runtime.onMessage.callback({action:'connect'}, sender, reply);
  assert.equal(connect({id:runtime.id, url:'https://example.invalid/'}, () => {}), false);
  const before = attempts;
  const response = await new Promise(resolve => {
    const sender = {id:runtime.id, url:runtime.getURL('popup.html') + '#connect'};
    assert.equal(connect(sender, resolve), true);
  });
  assert.deepEqual(response, {ok:true});
  assert.equal(attempts, before + 1);
  assert.deepEqual(commands.slice(-3), ['browser.enroll','bookmarks.apply','browser.synced']);
} else {
  // 重启后重新临时加载，仍可复用原书签映射，但须重新领取此次安装的邀请。
  await runtime.onInstalled.callback({reason:'install'});
  for (let i = 0; i < 100 && saved.installRetryUntil; ++i) await pause(50);
  assert.equal(saved.installRetryUntil, undefined);
  assert.equal(attempts, 3);
  assert.deepEqual(commands.slice(-3), ['browser.enroll','bookmarks.apply','browser.synced']);
}
