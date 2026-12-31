// 设置页只转换连接方式的显示名称，保留既有配置值和后台消息协议。
import {originOf} from './policy.mjs';
import {endpoint} from './remote-vault.mjs';
const api = globalThis.browser ?? chrome;
const el = id => document.getElementById(id);
const config = await api.storage.local.get(['pairingToken','autoOrigins','savePages','remoteAddress','connectionMode']);
el('address').value=config.remoteAddress??'';
function showMode(remote) {
  el('mode').textContent = remote ? '连接服务器' : '本地配对';
}
showMode(config.connectionMode === 'webdav');
el('token').value = config.pairingToken ?? '';
el('origins').value = (config.autoOrigins ?? []).join('\n');
let offered, offerVersion = 0;
function display(pages) {
  el('rules').textContent = Object.values(pages ?? {}).join('\n') || '当前逐次确认保存';
}
// 展示已保存的规则不代表用户刚刚预览过。切换连接、重新读取或撤销时让在途回执一起失效。
function discardOffer() {
  offerVersion++;
  offered = undefined;
  el('enableSave').disabled = true;
  display(config.savePages);
}
discardOffer();

async function readSites() {
  const result = await api.runtime.sendMessage({action:'saveSites'});
  if (!result?.ok) throw new Error(result?.error || '无法读取成功页');
  return result.payload;
}

// 核对完整网址和库身份，不能以主机权限相同代替成功页相同。返回顺序不影响比较。
function sameSites(left, right) {
  const sites = Object.keys(left.pages);
  return left.vaultID === right.vaultID && sites.length === Object.keys(right.pages).length &&
    sites.every(site => left.pages[site] === right.pages[site]);
}
function action(id, run) {
  el(id).onclick = async () => {
    try { await run(); } catch (error) { el('status').textContent = error.message; }
  };
}
function patterns(origins) {
  // 扩展匹配模式按主机授权，实际处理仍按协议、主机和端口完整核对。
  return [...new Set(origins.map(origin => 'https://' + new URL(origin).hostname + '/*'))];
}
async function allow(origins) {
  if (!origins.length) return;
  const permissions = {origins:patterns(origins)};
  if (await api.permissions.contains(permissions)) return;
  if (!await api.permissions.request(permissions)) throw new Error('需要网站权限');
}
async function register(autoOrigins, savePages) {
  const matches = patterns([...autoOrigins, ...Object.keys(savePages)]);
  const id = 'pbsync-allowed-sites';
  const installed = await api.scripting.getRegisteredContentScripts({ids:[id]});
  if (!matches.length) {
    if (installed.length) await api.scripting.unregisterContentScripts({ids:[id]});
    return;
  }
  const entry = {id,matches,js:['content.js'],runAt:'document_idle',allFrames:false,persistAcrossSessions:true};
  if (installed.length) await api.scripting.updateContentScripts([entry]);
  else await api.scripting.registerContentScripts([entry]);
}
async function reset() {
  discardOffer();
  await register([], {});
  const removals = Object.keys(await api.storage.local.get(null)).filter(key => key.startsWith('bookmarkRemoval:'));
  await api.storage.local.remove([...removals,'bookmarkIncompleteSnapshot','pairingToken','bookmarkConnected','bookmarkBaseline','savePages','saveVault','autoOrigins']);
  await api.storage.session.clear();
  config.savePages = {};
  el('origins').value = '';
  display({});
}
async function connect(action,access) {
  discardOffer();
  const result=await api.runtime.sendMessage({action,access});
  if(!result.ok) throw new Error(result.error);
  showMode(action !== 'useLocal');
}
action('remote',async()=>{
  const url=endpoint(el('address').value);
  if(!await api.permissions.request({origins:[url.protocol+'//'+url.hostname+'/*']})) throw new Error('请允许扩展访问此服务器');
  const access={address:url.href,user:el('user').value,password:el('access').value,master:el('master').value};
  el('access').value=''; el('master').value='';
  await connect('unlockRemote',access); el('status').textContent='已解锁远端保险库';
});
action('lockRemote',async()=>{await connect('lockRemote'); el('status').textContent='已锁定远端保险库';});
action('local',async()=>{await connect('useLocal'); el('status').textContent='已切换到本地配对';});
action('pair',async () => {
  const token = el('token').value.trim();
  if (Uint8Array.from(atob(token)).length !== 32) throw new Error('配对密钥格式不正确');
  const old = await api.storage.local.get('pairingToken');
  if (old.pairingToken !== token) await reset();
  await connect('useLocal');
  await api.storage.local.set({pairingToken:token});
  el('status').textContent = '配对已保存';
});
action('revoke',async () => {
  await reset();
  el('token').value = '';
  el('status').textContent = '已移除配对';
});
action('saveOrigins',async () => {
  const origins = [...new Set(el('origins').value.split(/\r?\n/).map(s=>s.trim()).filter(Boolean).map(originOf))];
  if (origins.includes(null)) throw new Error('请输入 HTTPS 网站地址');
  await allow(origins);
  const {savePages={}} = await api.storage.local.get('savePages');
  await register(origins,savePages);
  await api.storage.local.set({autoOrigins:origins});
  el('status').textContent = '自动填入网站已更新';
});
action('readSave',async () => {
  discardOffer();
  const version = offerVersion;
  const sites = await readSites();
  if (version !== offerVersion) return;
  offered = sites;
  display(offered.pages);
  el('enableSave').disabled = false;
});
action('enableSave',async () => {
  if (!offered) return;
  const proposal = offered;
  const origins = Object.keys(proposal.pages);
  discardOffer();
  const version = offerVersion;
  await allow(origins);
  if (version !== offerVersion) return;
  // 权限弹窗期间用户可能在另一个窗口更换保险库或修改成功页，写入前重新核对。
  const current = await readSites();
  if (version !== offerVersion) return;
  if (!sameSites(proposal, current)) throw new Error('保险库或成功页已变化，请重新读取并确认');
  const {autoOrigins=[]} = await api.storage.local.get('autoOrigins');
  if (version !== offerVersion) return;
  await register(autoOrigins, proposal.pages);
  if (version !== offerVersion) return;
  await api.storage.local.set({savePages:proposal.pages,saveVault:proposal.vaultID});
  config.savePages = proposal.pages;
  if (version !== offerVersion) return;
  display(config.savePages);
  el('status').textContent = origins.length ? '已启用所列成功页的自动保存' : '已恢复逐次确认';
});
action('disableSave',async () => {
  discardOffer();
  const {autoOrigins=[]} = await api.storage.local.get('autoOrigins');
  await api.storage.local.remove(['savePages','saveVault']);
  config.savePages = {};
  display({});
  await register(autoOrigins,{});
  el('status').textContent = '已恢复逐次确认';
});
