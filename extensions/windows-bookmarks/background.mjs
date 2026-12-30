// 三个独立的 Windows 扩展共用同步逻辑；目标身份由各自的构建包固定。网站没有本模块的消息入口。
import channel from './target.mjs';
import {BrowserConnection} from './connection.mjs';
import {BookmarkSync} from './bookmarks.mjs';
import {RemoteVault} from './remote-vault.mjs';
import {bookmarkCheckpoint,remoteBookmarks} from './remote-bookmarks.mjs';
import {manualCredential} from './credentials.mjs';
import {originOf} from './policy.mjs';

const api = globalThis.browser ?? chrome;
const connection = new BrowserConnection(api, channel, async () => {
  const response = await fetch(api.runtime.getURL('invitation.json'), {cache: 'no-store'});
  if (!response.ok) throw new Error('请在 Gsync 中重新点击此浏览器的连接按钮。');
  return response.json();
});
const sync = new BookmarkSync(api, payload => connection.request(payload));
let remote, remoteSync, checkpoint, session = 0;
const mode = async () => (await api.storage.local.get('connectionMode')).connectionMode ?? 'local';
let active;
let timer;

// 先在局部准备整套直连会话。异步读取、解锁或保存期间切换模式时，不得把旧连接挂回后台。
async function unlockRemote(access, generation) {
  function checkCurrent() {
    if (generation !== session) throw new Error('解锁操作已取消');
  }
  const saved = await api.storage.local.get('installationId');
  checkCurrent();
  const installationId = saved.installationId || crypto.randomUUID();
  const vault = await RemoteVault.open(access);
  try {
    checkCurrent();
    // 映射、删除记录和首次快照只保存在此会话内。持久化一次写入配置，失败时不公布已解锁状态。
    const state = bookmarkCheckpoint(vault, installationId);
    const engine = new BookmarkSync({bookmarks:api.bookmarks, storage:{local:state.memory}},
      request => remoteBookmarks(vault, request));
    await api.storage.local.set({installationId, connectionMode:'webdav',
      remoteAddress:vault.url.href, remoteBookmarksEnabled:false});
    checkCurrent();
    remote = vault;
    checkpoint = state;
    remoteSync = engine;
  } catch (error) {
    vault.close();
    throw error;
  }
}

// 只在本次解锁期间记住网站和账号，不将直连保险库的账号标识或访问过的网站写入磁盘。
const autoFill = new Map();
async function credential(message) {
  const generation=session, isRemote=await mode()==='webdav', current=remote;
  if(isRemote && !current) throw new Error('请先解锁远程保险库');
  return manualCredential(api,message,async payload=>{
    if(generation!==session) throw new Error('保险库已锁定或切换');
    const result=await (isRemote?current.requestCredential(payload.command,payload):connection.request(payload));
    if(generation!==session) throw new Error('保险库已锁定或切换');
    return result;
  });
}
api.tabs?.onUpdated?.addListener(async (tabId, change, tab)=>{
  if(change.status!=='complete' || !tab.active || !tab.url) return;
  const origin=originOf(tab.url), itemID=autoFill.get(origin);
  if(!itemID) return;
  try { await credential({action:'fill',itemID,automatic:true,tabId,origin}); }
  catch { autoFill.delete(origin); }
});

// 同一后台实例只运行一次配对和合并。首次合并由客户端的「连接」操作授权，共用引擎先保存本地快照。
function synchronize(explicit = false) {
  // 用户选择配置后需重新读取邀请，不能把正在进行的定时同步当作这次点击的结果。
  if (active) return explicit ? active.catch(() => {}).then(() => synchronize(true)) : active;
  active = (async () => {
    if (await mode()==='webdav') {
      if (!remoteSync) {
        if (explicit) throw new Error('请先解锁远程保险库');
        return;
      }
      if (!explicit && !(await api.storage.local.get('remoteBookmarksEnabled')).remoteBookmarksEnabled) return;
      const state=checkpoint;
      await state.load();
      await remoteSync.sync({firstConfirmed:explicit});
      await state.save();
      if(explicit) await api.storage.local.set({remoteBookmarksEnabled:true});
      return;
    }
    await connection.pair(explicit);
    await sync.sync({firstConfirmed: true});
    await connection.request({command: 'browser.synced'});
    await api.storage.local.remove('installRetryUntil');
    await api.action.setBadgeText({text: ''});
  })().catch(async error => {
    if (await mode()==='local') await api.storage.local.set({bookmarkLastError: String(error.message || error).slice(0, 400)});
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
api.bookmarks.onRemoved.addListener(async (id,info) => {
  const engine=await mode()==='local'?sync:remoteSync;
  if(engine) await engine.recordRemoval(id,info);
  schedule();
});
api.alarms.create('pbsync-windows-bookmarks', {periodInMinutes: 1});
api.alarms.onAlarm.addListener(alarm => { if (alarm.name === 'pbsync-windows-bookmarks') schedule(); });
api.runtime.onMessage.addListener((message, sender, respond) => {
  const popup = api.runtime.getURL('popup.html');
  // 只受理扩展自身的普通弹窗，导航到带片段的旧地址不能发起配对。
  if (sender.id !== api.runtime.id || sender.url !== popup) return false;
  async function perform() {
    if (['unlockRemote','local','lockRemote','chooseRemote'].includes(message.action)) {
      const generation=++session;
      autoFill.clear();
      remote?.close();
      remote=undefined; remoteSync=undefined; checkpoint=undefined;
      if (active) await active.catch(()=>{});
      if(generation!==session) throw new Error('连接方式已变化');
      if (message.action==='lockRemote') return;
      if (message.action==='local') { await api.storage.local.set({connectionMode:'local'}); return; }
      if (message.action==='chooseRemote') { await api.storage.local.set({connectionMode:'webdav'}); return; }
      return unlockRemote(message.access, generation);
    }
    if(message.action==='state') return {mode:await mode(),unlocked:!!remote};
    if(message.action==='setAutoFill') {
      const [tab]=await api.tabs.query({active:true,currentWindow:true});
      const origin=originOf(tab?.url);
      if(!origin || origin!==message.origin) throw new Error('活动网站已变化');
      if(!message.itemID) { autoFill.delete(origin); return; }
      // 显式授权时先核对当前保险库可见的账号，后续自动请求禁止触发桌面授权框。
      const {items}=await credential({action:'accounts',origin,tabId:tab.id});
      if(!items.some(i=>i.id===message.itemID)) throw new Error('所选账号不属于当前网站');
      autoFill.set(origin,message.itemID);
      return;
    }
    if(['accounts','fill','saveCredential'].includes(message.action)) {
      const result=await credential(message);
      if(message.action==='accounts') result.auto=autoFill.get(result.origin)??'';
      return result;
    }
    if (message.action !== 'sync') throw new Error('操作无效');
    return synchronize(true);
  }
  perform().then(payload=>respond(payload===undefined?{ok:true}:{ok:true,payload}),error=>respond({error:error.message}));
  return true;
});
