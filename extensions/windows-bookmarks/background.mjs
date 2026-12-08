// 三个独立的 Windows 扩展共用同步逻辑；目标身份由各自的构建包固定。网站没有本模块的消息入口。
import channel from './target.mjs';
import {BrowserConnection} from './connection.mjs';
import {BookmarkSync} from './bookmarks.mjs';

const api = globalThis.browser ?? chrome;
const connection = new BrowserConnection(api, channel, async () => {
  const response = await fetch(api.runtime.getURL('invitation.json'), {cache: 'no-store'});
  if (!response.ok) throw new Error('请在 PBsync 中重新点击此浏览器的连接按钮。');
  return response.json();
});
const sync = new BookmarkSync(api, payload => connection.request(payload));
let active;
let timer;

// 同一后台实例只运行一次配对和合并。首次合并由客户端的「连接」操作授权，共用引擎先保存本地快照。
function synchronize(explicit = false, requireInvitation = false) {
  // 用户指定配置的连接必须领取本轮邀请；正在进行的定时同步只能串行在它之前完成。
  if (active) return explicit ? active.catch(() => {}).then(() => synchronize(true, requireInvitation)) : active;
  active = (async () => {
    await connection.pair(explicit, requireInvitation);
    await sync.sync({firstConfirmed: true});
    await connection.request({command: 'browser.synced'});
    await api.storage.local.remove('installRetryUntil');
    await api.action.setBadgeText({text: ''});
  })().catch(async error => {
    await api.storage.local.set({bookmarkLastError: String(error.message || error).slice(0, 400)});
    await api.action.setBadgeText({text: '!'});
    throw error;
  }).finally(() => { active = undefined; });
  return active;
}

function schedule() {
  if (timer) return;
  timer = setTimeout(() => {
    timer = undefined;
    synchronize().catch(() => {});
  }, 850);
}
api.runtime.onInstalled.addListener(async details => {
  if (details.reason === 'install') await api.storage.local.set({installRetryUntil: Date.now() + 10 * 60 * 1000});
  schedule();
});
api.runtime.onStartup.addListener(schedule);
for (const name of ['onCreated', 'onChanged', 'onMoved', 'onChildrenReordered', 'onImportEnded']) {
  api.bookmarks[name]?.addListener(schedule);
}
api.bookmarks.onRemoved.addListener((id, info) => sync.recordRemoval(id, info).then(schedule));
api.alarms.create('pbsync-windows-bookmarks', {periodInMinutes: 1});
api.alarms.onAlarm.addListener(alarm => { if (alarm.name === 'pbsync-windows-bookmarks') schedule(); });
api.runtime.onMessage.addListener((message, sender, respond) => {
  const popup = api.runtime.getURL('popup.html');
  const direct = message.action === 'connect' && channel !== 'firefox';
  if (sender.id !== api.runtime.id || (sender.url !== popup && sender.url !== popup + '#connect') ||
      (!direct && message.action !== 'sync')) return false;
  synchronize(true, direct).then(() => respond({ok: true}), error => respond({error: error.message}));
  return true;
});
