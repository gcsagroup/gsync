// 手动填充和保存只接受扩展弹窗请求。凭据跨入网页前再次核对当前顶层文档、URL 和来源。
import {originOf} from './policy.mjs';

async function active(api) {
  const [tab]=await api.tabs.query({active:true,currentWindow:true});
  if(!tab?.id || !originOf(tab.url)) throw new Error('请选择当前 HTTPS 网站');
  return tab;
}
// 在隔离世界执行，不注册窗口消息或捕获后续表单提交。页面导航会清除本次随机文档标记。
function formAction(action,expected,token,credential) {
  if(window!==window.top || location.href!==expected || location.protocol!=='https:') throw new Error('页面已变化');
  if(action==='mark') { globalThis.__pbsyncManualDocument=token; return true; }
  if(globalThis.__pbsyncManualDocument!==token) throw new Error('文档已替换，请重新操作');
  const visible=e=>!e.disabled && !e.readOnly && !!e.getClientRects().length && getComputedStyle(e).visibility==='visible';
  const secrets=[...document.querySelectorAll('input[type=password]')].filter(visible);
  if(secrets.length!==1) throw new Error('无法唯一确定密码输入框');
  const password=secrets[0], form=password.form;
  if(form && new URL(form.action,location.href).origin!==location.origin) throw new Error('表单提交目标与网站不符');
  const users=[...(form??document).querySelectorAll('input[autocomplete=username],input[type=text],input[type=email]')].filter(visible);
  const named=users.filter(e=>e.autocomplete==='username');
  const user=named.length===1?named[0]:users.length===1?users[0]:null;
  if(!user) throw new Error('无法唯一确定用户名');
  if(action==='capture') return {username:user.value,password:password.value};
  const set=Object.getOwnPropertyDescriptor(HTMLInputElement.prototype,'value').set;
  for(const [element,value] of [[user,credential.username],[password,credential.password]]) {
    set.call(element,value);
    element.dispatchEvent(new Event('input',{bubbles:true}));
    element.dispatchEvent(new Event('change',{bubbles:true}));
  }
  return true;
}
export async function manualCredential(api,request,send) {
  const tab=await active(api), origin=originOf(tab.url), token=crypto.randomUUID();
  if(request.origin && (origin!==request.origin || tab.id!==request.tabId)) throw new Error('活动页面已变化');
  const invoke=async (action,credential=null)=>{
    const [response]=await api.scripting.executeScript({target:{tabId:tab.id,frameIds:[0]},func:formAction,
      args:[action,tab.url,token,credential]});
    if(!response?.result) throw new Error('无法访问当前表单，请刷新后重试');
    return response.result;
  };
  if(request.action==='accounts') return {origin,items:await send({command:'credential.list',url:tab.url})};
  await invoke('mark');
  if(request.action==='fill') {
    const credential=await send({command:'credential.fill',itemID:request.itemID,url:tab.url,automatic:!!request.automatic});
    const current=await active(api);
    if(current.id!==tab.id || current.url!==tab.url) throw new Error('活动页面已变化');
    await invoke('fill',credential);
    return {};
  }
  const candidate=await invoke('capture');
  const current=await active(api);
  if(current.id!==tab.id || current.url!==tab.url) throw new Error('活动页面已变化');
  await send({command:'credential.save',url:tab.url,itemID:request.itemID??'',...candidate});
  return {};
}
