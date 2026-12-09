import {endpoint} from './remote-vault.mjs';
// 扩展弹窗仅显示本浏览器的连接状态和重试操作，配对材料不进入界面或剪贴板。
const api = globalThis.browser ?? chrome;
const status = document.getElementById('status');
const button = document.getElementById('sync');
const $=id=>document.getElementById(id);
async function command(action,extra={}) {
  const result=await api.runtime.sendMessage({action,...extra});
  if(!result?.ok) throw new Error(result?.error??'扩展后台不可用');
  return result.payload;
}
function bind(id,handler) {
  $(id).onclick=async()=>{
    $(id).disabled=true;
    try { await handler(); } catch(e) { status.textContent=e.message; }
    finally { $(id).disabled=false; }
  };
}
document.getElementById('title').textContent = api.runtime.getManifest().name;
async function refresh() {
  const state = await api.storage.local.get(['lastSync', 'bookmarkLastError','remoteAddress']);
  const session=await command('state');
  if(session.mode==='webdav') {
    $('mode').value='webdav'; $('remote').hidden=false;
    if(!$('address').value) $('address').value=state.remoteAddress??'';
    status.textContent=session.unlocked?'远端保险库已解锁':'远端保险库已锁定';
    return;
  }
  status.textContent = state.bookmarkLastError || (state.lastSync
    ? '最近同步 ' + new Date(state.lastSync).toLocaleString() : '等待 PB Sync 完成连接');
}
async function synchronize(action) {
  button.disabled = true;
  try {
    const result = await api.runtime.sendMessage({action});
    if (!result.ok) throw new Error(result.error);
    await refresh();
  } catch (error) { status.textContent = error.message; }
  finally { button.disabled = false; }
}
button.onclick = () => synchronize('sync');
$('mode').onchange=async()=>{
  $('remote').hidden=$('mode').value!=='webdav';
  $('items').replaceChildren(new Option('新账号',''));
  if($('remote').hidden) {
    await command('local');
    await refresh();
  } else {
    await command('chooseRemote');
    const state=await api.storage.local.get('remoteAddress');
    $('address').value=state.remoteAddress??'';
    status.textContent='请输入 WebDAV 访问凭据，以及保险库主密码或恢复密钥';
  }
};
bind('unlock',async()=>{
  const address=$('address').value.trim(), url=endpoint(address);
  // 只有用户点击后才申请所选端点的主机权限。主密码只交给扩展后台派生密钥。
  if(!await api.permissions.request({origins:[url.protocol+'//'+url.hostname+'/*']})) throw new Error('尚未允许访问该 WebDAV 主机');
  const access={address,user:$('user').value,password:$('access').value,master:$('master').value};
  $('access').value=''; $('master').value='';
  await command('unlockRemote',{access}); await refresh();
});
bind('lock',async()=>{ await command('lockRemote'); $('items').replaceChildren(new Option('新账号','')); await refresh(); });
bind('accounts',async()=>{
  const {origin,items,auto}=await command('accounts');
  $('items').replaceChildren(new Option('新账号',''),...items.map(i=>new Option(i.title+' · '+i.username,i.id)));
  if(auto || items.length===1) $('items').value=auto || items[0].id;
  $('autoFill').dataset.origin=origin;
  $('autoFill').disabled=!items.length;
  $('autoFill').checked=!!auto;
  status.textContent=origin+' · '+items.length+' 个账号';
});
bind('autoFill',async()=>{
  const box=$('autoFill'), enabled=box.checked, origin=box.dataset.origin;
  try {
    if(enabled && !$('items').value) throw new Error('请选择要自动填充的账号');
    if(enabled && !await api.permissions.request({origins:[new URL(origin).protocol+'//'+new URL(origin).hostname+'/*']}))
      throw new Error('尚未允许访问此网站');
    await command('setAutoFill',{origin,itemID:enabled?$('items').value:''});
  } catch(error) { box.checked=!enabled; throw error; }
});
bind('fill',async()=>{
  if(!$('items').value) throw new Error('请选择要填充的账号');
  await command('fill',{itemID:$('items').value}); status.textContent='已填写所选账号';
});
bind('save',async()=>{
  await command('saveCredential',{itemID:$('items').value}); status.textContent='已保存网站账号';
});
api.storage.onChanged.addListener(refresh);
// 桌面向导打开本扩展专用页面时直接连接；后台仍要求有效邀请，地址中不含授权材料。
if (location.hash === '#connect') synchronize('connect');
else refresh();
