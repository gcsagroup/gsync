// 在独立临时浏览器配置加载构建产物。只通过属于测试子进程的匿名调试管道通信，不访问日常浏览器配置。
import assert from 'node:assert/strict';
import {spawn} from 'node:child_process';
import {mkdtemp, mkdir, readFile, writeFile, rm, stat} from 'node:fs/promises';
import {tmpdir} from 'node:os';
import {join, dirname, resolve} from 'node:path';
import {setTimeout as delay} from 'node:timers/promises';

const [program, resource] = process.argv.slice(2);
// macOS 的完整扩展直接使用打包目录，Windows 安装包内的资源须先按原样展开。
const directory=(await stat(resource)).isDirectory();
const bundle=directory?null:JSON.parse(await readFile(resource,'utf8'));
const temp = await mkdtemp(join(tmpdir(), 'pbsync-browser-'));
const extension = directory?resolve(resource):join(temp, 'extension'), profile = join(temp, 'profile');
if(!directory) await mkdir(extension);
const icons=new Set(Object.values(bundle ? JSON.parse(bundle.files['manifest.json']).icons : {}));
for (const [name, contents] of Object.entries(bundle?.files??{})) {
  assert.equal(dirname(name), '.');
  await writeFile(join(extension, name), icons.has(name) ? Buffer.from(contents, 'base64') : contents);
}
const child = spawn(program, ['--headless=new','--disable-gpu','--no-first-run','--no-default-browser-check',
  '--disable-background-networking','--disable-sync','--remote-debugging-pipe','--enable-unsafe-extension-debugging',
  '--user-data-dir='+profile,'about:blank'], {stdio:['ignore','ignore','ignore','pipe','pipe'],windowsHide:true});
const pending=new Map();
let sequence=0, incoming='';
child.stdio[4].setEncoding('utf8').on('data',part=>{
  incoming+=part;
  for(let split;(split=incoming.indexOf('\0'))>=0;) {
    const message=JSON.parse(incoming.slice(0,split));
    incoming=incoming.slice(split+1);
    const waiter=pending.get(message.id);
    if(!waiter) continue;
    pending.delete(message.id); clearTimeout(waiter.timeout);
    if(message.error) waiter.fail(new Error(message.error.message)); else waiter.ok(message.result);
  }
});
function send(method,params={},sessionId) {
  const id=++sequence;
  return new Promise((ok,fail)=>{
    const timeout=setTimeout(()=>{pending.delete(id);fail(new Error('浏览器操作超时 '+method));},10000);
    pending.set(id,{ok,fail,timeout});
    child.stdio[3].write(JSON.stringify({id,method,params,sessionId})+'\0');
  });
}
try {
  const version=await send('Browser.getVersion');
  try {
    const loadedPackage=await send('Extensions.loadUnpacked',{path:extension});
    const identity='chrome-extension://'+loadedPackage.id+'/';
    if(bundle) assert.equal(identity,bundle.identity);
    const {targetId}=await send('Target.createTarget',{url:identity+'popup.html'});
    const {sessionId}=await send('Target.attachToTarget',{targetId,flatten:true});
    const evaluate=async expression=>{
      const r=await send('Runtime.evaluate',{expression,awaitPromise:true,returnByValue:true},sessionId);
      if(r.exceptionDetails) throw new Error('扩展页面执行失败');
      return r.result.value;
    };
    let loaded=false;
    for(let i=0;i<40&&!loaded;++i) {
      loaded=await evaluate("typeof chrome.runtime?.getManifest==='function' && !!document.getElementById('sync')");
      if(!loaded) await delay(150);
    }
    assert(loaded,'浏览器未加载此开发扩展包');
    if(directory) {
      const state=()=>evaluate("chrome.runtime.sendMessage({action:'connection'})");
      assert.deepEqual((await state()).payload,{remote:false,unlocked:false});
      assert((await evaluate("chrome.runtime.sendMessage({action:'lockRemote'})")).ok);
      assert.deepEqual((await state()).payload,{remote:true,unlocked:false});
      assert((await evaluate("chrome.runtime.sendMessage({action:'useLocal'})")).ok);
      assert.equal((await state()).payload.remote,false);
    } else {
      const response=await evaluate("chrome.runtime.sendMessage({action:'state'})");
      assert.equal(response.ok,true); assert.equal(response.payload.mode,'local');
      assert(await evaluate("document.getElementById('fill') && document.getElementById('unlock') && document.getElementById('sync') !== null"));
    }
    console.log(version.product+' · 扩展弹窗和后台通信通过');
  } finally { await send('Browser.close').catch(()=>{}); }
} finally {
  for(let i=0;i<50 && child.exitCode===null;i++) await delay(100);
  if(child.exitCode===null) child.kill();
  // 只清理本次 mkdtemp 创建且位于系统临时目录下的配置。
  assert.equal(dirname(resolve(temp)),resolve(tmpdir()));
  await rm(temp,{recursive:true,force:true,maxRetries:8,retryDelay:250});
}
