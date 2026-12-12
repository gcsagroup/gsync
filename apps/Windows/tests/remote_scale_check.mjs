// 准备完整的加密规模样本，再经实际 HTTP 服务采样。建样直接写入测试目录，避免将准备耗时混入用户操作。
import assert from 'node:assert/strict';
import {createHash} from 'node:crypto';
import {writeFile,readdir} from 'node:fs/promises';
import {join} from 'node:path';
import {RemoteVault} from '../../../extensions/browser/remote-vault.mjs';
import {RemoteLookup} from '../../../extensions/browser/remote-lookup.mjs';
import {encodeValue} from '../../../extensions/browser/vault-wire.mjs';

const [directory,address,countText]=process.argv.slice(2), count=Number(countText);
assert([10000,100000].includes(count));
assert((await readdir(directory)).every(name=>name==='.pbsync-writer.lock'));
const master='scale-fixture', origin='https://measure.example.test', toolbar='62b3a4bb-4826-4856-8fb2-cff155b7d801';
const digest=data=>createHash('sha256').update(data).digest('hex');
const seed=new RemoteVault();
seed.id=crypto.randomUUID(); seed.salt=crypto.getRandomValues(new Uint8Array(32));
const kdf=await crypto.subtle.importKey('raw',new TextEncoder().encode(master),'PBKDF2',false,['deriveKey']);
seed.key=await crypto.subtle.deriveKey({name:'PBKDF2',hash:'SHA-256',salt:seed.salt,iterations:600000},kdf,{name:'AES-GCM',length:256},false,['encrypt','decrypt']);
const initial={name:'规模测试',generation:1,operation:crypto.randomUUID(),max:[count,count],pages:{},lookup:{}};
const pages=new Map(),groups=new Map(),chunkRefs=new Set();
async function put(value,type) {
  const bytes=await seed.seal(value,type), name=digest(bytes)+'.pbo';
  await writeFile(join(directory,name),bytes,{flag:'wx'});
  return name;
}
const data=Buffer.alloc(8*1024*1024), chunks=[];
for(let offset=0;offset<data.length;offset+=262144) {
  const part=data.subarray(offset,offset+262144); part.fill(offset/262144);
  const h=digest(part),ref=await put({data:part},'chunk/'+h); chunkRefs.add(ref);
  chunks.push({digest:h,ref,size:part.length});
}
const attachment={id:crypto.randomUUID(),name:'fixture.bin',mediaType:'application/octet-stream',data:'',digest:digest(data),remoteSize:data.length,chunks};
let target;
async function record(i) {
  const books=i<count/2, root=i<2;
  const it={id:root?(i?toolbar.slice(0,-1)+'2':toolbar):crypto.randomUUID(),kind:root?'folder':books?'bookmark':'login',title:'synthetic '+i,
    order:i,urls:root?[]:[i===count-1?origin+'/':'https://group'+(i%100)+'.example.test/'],fields:books?{}:{username:'sample',password:'fixture'},
    notes:'',attachments:i===count-1?[attachment]:[],tags:[],sourceData:{}};
  if(books && !root) it.parentID=toolbar;
  if(root) it.fields.browserRoot=i?'other':'toolbar';
  const rev={id:crypto.randomUUID(),deviceID:seed.id,parents:[],time:{milliseconds:1,counter:0},item:it,deleted:false};
  const previous=[];
  if(i===count-1) {
    const old={...rev,id:crypto.randomUUID(),item:{...it,title:'previous'}};
    previous.push(await put({revision:old,previous:[]},'entry/'+it.id)); rev.parents=[old.id]; rev.time={milliseconds:2,counter:0}; target=it.id;
  }
  const hash=await put({revision:rev,previous},'entry/'+it.id);
  const projection={id:it.id,kind:it.kind,title:it.title,url:it.urls[0]??'',parent:it.parentID??'',username:it.fields.username??'',order:i};
  const slot=(books?'b/':'p/')+it.id.slice(0,2);
  if(!pages.has(slot)) pages.set(slot,{});
  pages.get(slot)[it.id]={...projection,revision:rev.id,hash,branches:[],time:rev.time,deviceID:rev.deviceID,deleted:false};
  const scopes=books?['d/'+projection.parent]:['s/'+new URL(it.urls[0]).origin]; if(root) scopes.push('folders');
  for(const scope of scopes) {
    if(!groups.has(scope)) groups.set(scope,[]);
    groups.get(scope).push(projection);
  }
}
// 初始文件均为正常主索引、条目、历史与块；测量期间编辑的条目引用 8 MiB 附件。
for(let start=0;start<count;start+=32) await Promise.all(Array.from({length:Math.min(32,count-start)},(_,j)=>record(start+j)));
for(const [slot,page] of pages) initial.pages[slot]=await put(page,'index/'+slot);
const shards=new Map();
for(const [scope,rows] of groups) {
  const id=digest(scope), prefix=id.slice(0,2), bounds={};
  rows.sort((a,b)=>a.order-b.order);
  for(let offset=0;offset<rows.length;offset+=48) {
    const leaf={};
    for(const row of rows.slice(offset,offset+48)) leaf[(BigInt(row.order)+(1n<<63n)).toString(16).padStart(16,'0')+row.id]=row;
    bounds[offset===0?'':Object.keys(leaf)[0]]=await put(leaf,'rows/'+id);
  }
  if(!shards.has(prefix)) shards.set(prefix,{});
  shards.get(prefix)[id]=await put(bounds,'group/'+id);
}
for(const [prefix,part] of shards) initial.lookup[prefix]=await put(part,'lookup/'+prefix);
await writeFile(join(directory,'manifest.pbv'),encodeValue({format:3,epoch:1,id:seed.id,salt:seed.salt,sealed:await seed.seal(initial,'manifest')}),{flag:'wx'});
const samples={unlock_ms:[],page_ms:[],site_ms:[],save_ms:[],save_requests:[],sent_bytes:[],received_bytes:[]};
let traffic;
async function metered(url,options) {
  const response=await fetch(url,options);
  assert(!chunkRefs.has(url.pathname.split('/').pop()),'标题编辑读取或写入了附件正文');
  traffic.calls++; traffic.sent+=options.body?.byteLength??0;
  traffic.received+=Number(response.headers.get('content-length')??0);
  return response;
}
for(let i=0;i<21;i++) {
  traffic={calls:0,sent:0,received:0};
  let start=performance.now();
  const vault=await RemoteVault.open({address,user:'fixture',password:'fixture-only',master},metered);
  samples.unlock_ms.push(performance.now()-start);
  start=performance.now();
  const page=await new RemoteLookup(vault,vault.root.lookup).query('d/'+toolbar,{order:100,id:''},64);
  samples.page_ms.push(performance.now()-start); assert.equal(page.length,64);
  start=performance.now();
  const match=await vault.requestCredential('credential.list',{url:origin});
  samples.site_ms.push(performance.now()-start); assert.equal(match[0].id,target);
  const prior=await vault.record(false,target);
  prior.item.title='updated '+i;
  traffic={calls:0,sent:0,received:0}; start=performance.now();
  await vault.commit(false,[vault.revise(prior.item,prior,false)]);
  samples.save_ms.push(performance.now()-start);
  samples.save_requests.push(traffic.calls); samples.sent_bytes.push(traffic.sent); samples.received_bytes.push(traffic.received);
  assert(traffic.sent<data.length/4); vault.close();
}
const stats=values=>{values.sort((a,b)=>a-b);return [values[10],values[19]].map(n=>Math.round(n*100)/100);};
console.log(JSON.stringify({entries:count,samples:21,attachment_bytes:data.length,...Object.fromEntries(Object.entries(samples).map(([k,v])=>[k,stats(v)]))}));
