// 插件 WebDAV 直连。访问凭据、主密钥、目录页和未提交对象都属于当前后台实例。
import {decodeValue, encodeValue} from './vault-wire.mjs';
import {RemoteLookup} from './remote-lookup.mjs';
import {originOf, normalizeUUID} from './policy.mjs';

const utf8 = new TextEncoder();
const limit = 2*1024*1024;
const hex = data => Array.from(new Uint8Array(data), b=>b.toString(16).padStart(2,'0')).join('');
const digest = async data => hex(await crypto.subtle.digest('SHA-256', data))+'.pbo';
const same = (a,b) => a.length===b.length && a.every((v,i)=>v===b[i]);
function expect(ok,message) { if(!ok) throw new Error(message); }

// 地址不携带凭据、查询或片段。本机调试允许回环 HTTP，其余地址要求 HTTPS。
export function endpoint(address) {
  const url=new URL(address);
  expect(!url.username && !url.password && !url.search && !url.hash &&
    (url.protocol==='https:' || (url.protocol==='http:' && ['127.0.0.1','localhost','[::1]'].includes(url.hostname))),
    '请输入使用 HTTPS 的服务器地址或本机回环地址');
  if(!url.pathname.endsWith('/')) url.pathname+='/';
  return url;
}
function slot(books,id) {
  expect(normalizeUUID(id)===id,'条目标识无效');
  return (books?'b/':'p/')+id.slice(0,2);
}
async function limitedBody(response) {
  const reader=response.body?.getReader(), chunks=[];
  let size=0;
  if(reader) {
    try {
      for(;;) {
        const {done,value}=await reader.read();
        if(done) break;
        size+=value.length;
        if(size>limit) { await reader.cancel(); throw new Error('远端对象超过上限'); }
        chunks.push(value);
      }
    } finally { reader.releaseLock(); }
  }
  const data=new Uint8Array(size);
  let offset=0;
  for(const part of chunks) { data.set(part,offset); offset+=part.length; }
  return data;
}

// 单个解锁会话的远端读写入口。书签和凭据共享清单，条件提交必须绑定候选的原始版本。
export class RemoteVault {
  // 调用方只将位置写入扩展配置。断开或切换保险库时必须释放本实例。
  static async open({address,user,password,master}, fetcher=fetch) {
    const vault=new RemoteVault();
    vault.url=endpoint(address);
    vault.controller=new AbortController();
    vault.fetcher=fetcher;
    const credential=utf8.encode(user+':'+password);
    expect(credential.length<=8192,'服务器登录信息过长');
    vault.auth='Basic '+btoa(String.fromCharCode(...credential));
    credential.fill(0);
    vault.cache=new Map(); vault.indexBytes=new Map(); vault.indexSize=0;
    const result=await vault.request('GET','manifest.pbv');
    expect(result.status===200,'无法打开远端保险库');
    const header=decodeValue(result.data);
    expect(header.format===3 && header.epoch===1 && normalizeUUID(header.id)===header.id &&
      header.salt instanceof Uint8Array && header.salt.length===32,'远端保险库格式无效');
    vault.id=header.id; vault.salt=header.salt;
    // 恢复密钥只在当前会话导入。主密码同形且标签不符时，在原清单上按主密码重试。
    if (master.length===44 && /^[A-Za-z0-9+/]{42}[AEIMQUYcgkosw048]=$/.test(master)) {
      const bytes=Uint8Array.from(atob(master),char=>char.charCodeAt(0));
      try {
        vault.key=await crypto.subtle.importKey('raw',bytes,'AES-GCM',false,['encrypt','decrypt']);
        await vault.install(header,result.tag);
        return vault;
      } catch(error) {
        if(error.name!=='OperationError') throw error;
      } finally { bytes.fill(0); }
    }
    const raw=utf8.encode(master);
    try {
      const kdf=await crypto.subtle.importKey('raw',raw,'PBKDF2',false,['deriveKey']);
      vault.key=await crypto.subtle.deriveKey({name:'PBKDF2',hash:'SHA-256',salt:vault.salt,iterations:600000},
        kdf,{name:'AES-GCM',length:256},false,['encrypt','decrypt']);
    } finally { raw.fill(0); }
    await vault.install(header,result.tag);
    return vault;
  }
  async request(method,name,data,headers={}) {
    expect(name==='manifest.pbv' || /^[0-9a-f]{64}\.pbo$/.test(name),'远端对象名无效');
    const response=await this.fetcher(new URL(name,this.url),{method,body:data,signal:this.controller.signal,redirect:'error',credentials:'omit',
      referrerPolicy:'no-referrer',cache:'no-store',headers:{Authorization:this.auth,...headers}});
    const tag=response.headers.get('ETag')??'';
    return {status:response.status,tag:/^"[!#-~]{0,2046}"$/.test(tag)?tag:'',
      data:method==='GET' && response.status===200?await limitedBody(response):new Uint8Array()};
  }
  // 中断当前网络传输并释放密钥；已经到达远端的条件提交仍以服务器清单为准。
  close() { this.controller.abort(); this.key=null; this.auth=''; this.cache.clear(); this.indexBytes.clear(); this.indexSize=0; this.root=null; }
  params(kind,iv) { return {name:'AES-GCM',iv,additionalData:utf8.encode('PBsync|3|'+this.id+'|1|'+kind)}; }
  async seal(value,kind) {
    const iv=crypto.getRandomValues(new Uint8Array(12)), clear=encodeValue(value);
    try {
      const cipher=new Uint8Array(await crypto.subtle.encrypt(this.params(kind,iv),this.key,clear));
      const sealed=new Uint8Array(12+cipher.length); sealed.set(iv); sealed.set(cipher,12);
      expect(sealed.length<=limit,'保险库对象超过上限');
      return sealed;
    } finally { clear.fill(0); }
  }
  async openBlock(bytes,kind) {
    expect(bytes.length>=28,'远端密文不完整');
    const clear=new Uint8Array(await crypto.subtle.decrypt(this.params(kind,bytes.subarray(0,12)),this.key,bytes.subarray(12)));
    try { return decodeValue(clear); } finally { clear.fill(0); }
  }
  async install(envelope,tag) {
    expect(envelope.format===3 && envelope.epoch===1 && envelope.id===this.id && same(envelope.salt,this.salt),
      '远端保险库身份已变化');
    const root=await this.openBlock(envelope.sealed,'manifest');
    expect(Number.isSafeInteger(root.generation) && root.generation>=0 && Object.keys(root.pages).length<=512,'远端清单无效');
    expect(root.lookup && Object.keys(root.lookup).length<=256,'远端保险库缺少新版查询索引');
    this.root=root; this.tag=tag;
  }
  async refresh() {
    const result=await this.request('GET','manifest.pbv',undefined,this.tag?{'If-None-Match':this.tag}:{});
    if(result.status===304) return;
    expect(result.status===200,'无法核对远端版本');
    await this.install(decodeValue(result.data),result.tag);
  }
  async block(hash,kind) {
    const index=/^(lookup|group|rows)\//.test(kind);
    if(index && this.indexBytes.has(hash)) return this.openBlock(this.indexBytes.get(hash),kind);
    const result=await this.request('GET',hash);
    expect(result.status===200 && await digest(result.data)===hash,'远端块缺失或摘要错误');
    const value=await this.openBlock(result.data,kind);
    if(index) {
      if(this.indexSize+result.data.length>8*1024*1024 || this.indexBytes.size>=128) { this.indexSize=0; this.indexBytes.clear(); }
      this.indexSize+=result.data.length; this.indexBytes.set(hash,result.data);
    }
    return value;
  }
  async put(value,kind) {
    const data=await this.seal(value,kind), hash=await digest(data);
    const result=await this.request('PUT',hash,data,{'If-None-Match':'*'});
    if(result.status===412) {
      const existing=await this.request('GET',hash);
      expect(existing.status===200 && same(existing.data,data),'远端对象摘要冲突');
    } else expect(result.status===201 || result.status===204,'远端对象未保存');
    return hash;
  }
  async page(key) {
    const hash=this.root.pages[key];
    if(!hash) return Object.create(null);
    if(this.cache.get(key)?.hash!==hash) this.cache.set(key,{hash,value:await this.block(hash,'index/'+key)});
    return this.cache.get(key).value;
  }
  async list(books) {
    await this.refresh();
    const rows=[];
    for(const key of Object.keys(this.root.pages)) {
      if(key.startsWith(books?'b/':'p/')) rows.push(...Object.values(await this.page(key)));
    }
    return rows;
  }
  async record(books,id) {
    const row=(await this.page(slot(books,id)))[id];
    expect(row,'条目不存在');
    return (await this.block(row.hash,'entry/'+id)).revision;
  }
  async writable() {
    if(this.checked) return;
    const probe=new Uint8Array(await crypto.subtle.digest('SHA-256',this.salt)), name=await digest(probe);
    const create=()=>this.request('PUT',name,probe,{'If-None-Match':'*'});
    expect([201,204,412].includes((await create()).status) && (await create()).status===412 &&
      [412,428].includes((await this.request('PUT',name,probe,{'If-Match':'"pbsync-impossible-probe-tag"'})).status),
      '服务未执行条件写入，此保险库只读');
    this.checked=true;
  }
  // 用不可变的原始父修订重试，跨设备冲突保留双方历史。提交回执丢失时只以操作 ID 认定成功。
  async commit(books,revisions) {
    if(!revisions.length) return;
    await this.writable();
    const op=revisions.at(-1).id;
    for(let attempt=0;attempt<4;attempt++) {
      await this.refresh();
      expect(this.tag,'服务缺少强 ETag，此保险库只读');
      const base=this.root, next=structuredClone(base), changed=new Map();
      const index=new RemoteLookup(this,next.lookup);
      for(const rev of revisions) {
        const it=rev.item,key=slot(books,it.id);
        if(!changed.has(key)) changed.set(key,structuredClone(await this.page(key)));
        const page=changed.get(key), old=page[it.id];
        if(old?.revision===rev.id) continue;
        expect(old || !rev.parents.length,'远端条目的父版本缺失');
        const hash=await this.put({revision:rev,previous:old?[old.hash]:[]},'entry/'+it.id);
        const branches=old?.branches?.slice()??[];
        if(old && old.revision!==rev.parents[0]) {
          const t=old.time, newer=rev.time.milliseconds>t.milliseconds || (rev.time.milliseconds===t.milliseconds &&
            (rev.time.counter>t.counter || (rev.time.counter===t.counter && (rev.deviceID>old.deviceID || (rev.deviceID===old.deviceID && rev.id>old.revision)))));
          if(!newer) { old.branches.push(hash); continue; }
          branches.push(old.hash);
        }
        page[it.id]={id:it.id,revision:rev.id,hash,branches,time:rev.time,deviceID:rev.deviceID,kind:it.kind,parent:it.parentID??'',
          title:it.title,order:it.order,url:it.urls[0]??'',username:it.fields.username??'',deleted:rev.deleted};
        await index.replace(books,old,page[it.id]);
        next.max[books?0:1]=Math.max(next.max[books?0:1],it.order);
      }
      await index.flush();
      for(const [key,page] of changed) next.pages[key]=await this.put(page,'index/'+key);
      if(await this.publishManifest(next,op,base)) return;
    }
    throw new Error('远端持续变化，请稍后重试');
  }
  // base 是创建候选清单时的原始对象。构建期间若被并发读取刷新，调用方须重新合并。
  // 固定此版本的强 ETag，避免写入历史页期间借用后续版本的标签覆盖其他操作。
  async publishManifest(next,op,base) {
    if(this.root!==base) return false;
    const tag=this.tag;
    expect(tag,'服务缺少强 ETag，无法提交清单');
    next.generation++; next.operation=op; next.previous=await this.put(base,'manifest-history');
    const envelope=encodeValue({format:3,epoch:1,id:this.id,salt:this.salt,sealed:await this.seal(next,'manifest')});
    let result;
    try { result=await this.request('PUT','manifest.pbv',envelope,{'If-Match':tag}); }
    catch {
      try {
        await this.refresh();
        let proof=this.root;
        for(let i=0;i<64 && proof.generation>base.generation;i++) {
          if(proof.operation===op) return true;
          if(!proof.previous) break;
          proof=await this.block(proof.previous,'manifest-history');
        }
      } catch {}
      throw new Error('保存结果待确认，请重新连接并核对条目');
    }
    if(result.status===412) return false;
    expect([201,204].includes(result.status),'清单未提交');
    // 回执到达时会话可能已刷新或关闭，避免把旧候选重新装入。后续读取重新核对清单。
    if(this.root===base) this.root=next;
    this.tag='';
    return true;
  }
  async requestCredential(command,request) {
    const origin=originOf(request.url);
    expect(origin,'只支持当前 HTTPS 网站');
    await this.refresh();
    if(command==='credential.list') return (await new RemoteLookup(this,this.root.lookup).query('s/'+origin,null,Infinity))
      .filter(r=>!r.deleted && r.kind==='login' && originOf(r.url)===origin)
      .map(({id,title,username})=>({id,title,username}));
    const prior=request.itemID?await this.record(false,request.itemID):null;
    if(request.expected!==undefined) expect(request.expected===(prior?.id??'new'),'条目已变化，请重新核对');
    if(prior) expect(!prior.deleted && prior.item.kind==='login' && originOf(prior.item.urls[0])===origin,'凭据与网站不匹配');
    if(command==='credential.fill') {
      expect(prior,'请选择网站账号');
      return {username:prior.item.fields.username,password:prior.item.fields.password};
    }
    expect(command==='credential.save' && typeof request.password==='string' && request.password.length>0 &&
      request.password.length<=16384 && typeof request.username==='string' && request.username.length<=8192,'凭据输入无效');
    const item=prior?.item??{id:crypto.randomUUID(),kind:'login',title:new URL(origin).hostname,urls:[origin+'/'],
      order:this.root.max[1]+1,fields:{},notes:'',tags:[],attachments:[],sourceData:{}};
    item.fields.username=request.username; item.fields.password=request.password;
    await this.commit(false,[this.revise(item,prior,false)]);
    return {id:item.id};
  }
  revise(item,prior,deleted) {
    const previous=prior?.time.milliseconds??0, now=Date.now();
    return {id:crypto.randomUUID(),deviceID:this.device??=crypto.randomUUID(),item,deleted,
      time:{milliseconds:now>previous?now:previous,counter:now>previous?0:prior.time.counter+1},parents:prior?[prior.id]:[]};
  }
}
