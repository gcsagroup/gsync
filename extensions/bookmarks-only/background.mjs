// 仅书签包的后台入口。手动合并只接受本扩展弹窗，书签事件不能代替首次确认。
import {NativeWrites} from './native-writes.mjs';
import {bookmarkJobs} from './bookmark-jobs.mjs';
import {encrypt,decrypt} from './crypto.mjs';
import {BookmarkSync} from './bookmarks.mjs';
const api = globalThis.browser ?? chrome;
async function native(payload) {
  const {pairingToken} = await api.storage.local.get('pairingToken');
  if (!pairingToken) throw new Error('请先保存收藏夹配对密钥');
  const request = await encrypt(payload,pairingToken);
  const response = await api.runtime.sendNativeMessage('com.gcsa.pbsync',request);
  if (!response?.sealed) throw new Error(response?.error ?? '本机 Gsync 无响应');
  const result = await decrypt(response,pairingToken,request);
  if (!result.ok) throw new Error(result.error);
  return result.payload;
}
const sync = new BookmarkSync(api,native,api.runtime.getBrowserInfo ? null : new NativeWrites(api));
const {schedule, removed, manual} = bookmarkJobs(api, sync);
for (const name of ['onCreated','onChanged','onMoved','onChildrenReordered','onImportEnded']) api.bookmarks[name]?.addListener(schedule);
api.bookmarks.onRemoved.addListener(removed);
api.alarms.create('pbsync-bookmarks',{periodInMinutes:1});
api.alarms.onAlarm.addListener(alarm=>{if(alarm.name==='pbsync-bookmarks') schedule();});
api.runtime.onMessage.addListener((message,sender,respond)=>{
  if(sender.id!==api.runtime.id || sender.url!==api.runtime.getURL('popup.html')) return false;
  manual(message.action).then(payload=>respond({payload})).catch(error=>respond({error:error.message}));
  return true;
});
