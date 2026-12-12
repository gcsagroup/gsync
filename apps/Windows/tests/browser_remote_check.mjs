// 对真实 Windows 服务和客户端创建的保险库进行跨语言读写，覆盖来源隔离、更新、历史和二进制边界。
import assert from 'node:assert/strict';
import {DirectSession} from '../../../extensions/browser/direct-session.mjs';
import {RemoteVault} from '../../../extensions/browser/remote-vault.mjs';
import {encodeValue,decodeValue} from '../../../extensions/browser/vault-wire.mjs';
import {bookmarkCheckpoint,remoteBookmarks} from '../../../extensions/browser/remote-bookmarks.mjs';

const scalar=[-9223372036854775808n,18446744073709551615n,'中文',false,null,new Uint8Array([0,255])];
assert.deepEqual(decodeValue(encodeValue(scalar)),scalar);
assert.throws(()=>decodeValue(Uint8Array.of(24,...Array(10).fill(255))));
assert.throws(()=>decodeValue(Uint8Array.of(50,255)));
const vault=await RemoteVault.open({address:process.argv[2],user:'fixture',password:'fixture-only',master:'fixture-master'});
// 从合成库口令派生同一恢复密钥，验证浏览器用一个 GET 即可进入，也拒绝其他库的密钥。
const credentials={address:process.argv[2],user:'fixture',password:'fixture-only'};
const kdf=await crypto.subtle.importKey('raw',new TextEncoder().encode('fixture-master'),'PBKDF2',false,['deriveBits']);
const bytes=new Uint8Array(await crypto.subtle.deriveBits({name:'PBKDF2',hash:'SHA-256',salt:vault.salt,iterations:600000},kdf,256));
let reads=0;
const countedFetch=(url,options)=>{ assert.equal(options.method,'GET'); reads++; return fetch(url,options); };
const recovered=await RemoteVault.open({...credentials,master:btoa(String.fromCharCode(...bytes))},countedFetch);
assert.equal(recovered.id,vault.id); assert.equal(reads,1); recovered.close();
bytes[0]^=1;
await assert.rejects(RemoteVault.open({...credentials,master:btoa(String.fromCharCode(...bytes))},countedFetch));
assert.equal(reads,2); bytes.fill(0);
// 读取一个站点不应触及任何按 UUID 分片的主索引或条目正文。
const blocks=[], realBlock=vault.block.bind(vault);
vault.block=async(hash,kind)=>{ blocks.push(kind); return realBlock(hash,kind); };
const nativeRows=await vault.requestCredential('credential.list',{url:'https://moved.example.test:8443/path'});
assert.equal(nativeRows.length,1); assert.equal(nativeRows[0].title,'attachment sample');
assert.deepEqual(blocks.map(k=>k.split('/')[0]),['lookup','group','rows']);
assert.deepEqual(await vault.requestCredential('credential.list',{url:'https://initial.example.test/'}),[]);
vault.block=realBlock;
const snapshot=await remoteBookmarks(vault,{command:'bookmarks.pull'});
assert(snapshot.items.some(row=>row.title==='concurrent'));
const bookmark={kind:'bookmark',id:crypto.randomUUID(),parentID:'62b3a4bb-4826-4856-8fb2-cff155b7d801',
  title:'browser bookmark',order:10,urls:['https://example.test/reading']};
assert((await remoteBookmarks(vault,{command:'bookmarks.apply',items:[bookmark],deleted:[]})).items.some(row=>row.id===bookmark.id));
const url='https://login.example.test/path';
const {id}=await vault.requestCredential('credential.save',{url,username:'browser-test',password:'synthetic-web-secret'});
assert.equal((await vault.requestCredential('credential.list',{url}))[0].id,id);
assert.deepEqual(await vault.requestCredential('credential.list',{url:'https://login.example.test.evil.test/'}),[]);
await assert.rejects(vault.requestCredential('credential.fill',{url:'https://other.example.test/',itemID:id}));
assert.equal((await vault.requestCredential('credential.fill',{url,itemID:id})).password,'synthetic-web-secret');
await vault.requestCredential('credential.save',{url,itemID:id,username:'browser-test',password:'updated-web-secret'});
// macOS 完整扩展复用同一远端格式。首次填充必须由用户触发，票据只能消费一次。
const apple=await DirectSession.open({address:process.argv[2],user:'fixture',password:'fixture-only',master:'fixture-master'},
  {bookmarks:{getTree:async()=>[{children:[{id:'1',title:'Bookmarks bar',children:[]}]}]}},crypto.randomUUID());
const preview=await apple.bookmarks('preview');
assert(preview.remoteCount>100);
assert.equal((await apple.credential({command:'credential.list',url}))[0].id,id);
const permit=await apple.credential({command:'credential.prepareFill',itemID:id,url,auto:false});
const redeem={command:'credential.redeemFill',url,permit:permit.permit};
assert.equal((await apple.credential(redeem)).password,'updated-web-secret');
await assert.rejects(apple.credential(redeem));
await assert.rejects(apple.credential({command:'credential.prepareFill',itemID:id,url,auto:true}));
const capture=await apple.credential({command:'credential.capture',url,username:'browser-test'});
await vault.requestCredential('credential.save',{url,itemID:id,username:'browser-test',password:'updated-web-secret'});
await assert.rejects(apple.credential({...capture,command:'credential.save',url,username:'browser-test',password:'stale'}));
apple.close();
// 模拟浏览器重新启动和再次只改一个嵌套字段，确认断开后能恢复同一原生书签映射。
const profile = crypto.randomUUID(), first = bookmarkCheckpoint(vault,profile);
await first.load();
const baseline = { [bookmark.id]: {title:"original",urls:[bookmark.urls[0]]} };
await first.memory.set({bookmarkMapping:{"42":bookmark.id},bookmarkBaseline:baseline});
await first.save();
const next = bookmarkCheckpoint(vault,profile);
await next.load();
assert.deepEqual((await next.memory.get("bookmarkBaseline")).bookmarkBaseline, baseline);
baseline[bookmark.id].title = "changed";
await next.memory.set({bookmarkBaseline:baseline});
await next.save();
const restored = bookmarkCheckpoint(vault,profile);
await restored.load();
assert.equal((await restored.memory.get("bookmarkBaseline")).bookmarkBaseline[bookmark.id].title,"changed");
vault.close();
await assert.rejects(vault.list(false));
console.log('Browser WebDAV interoperability, origin and wire limits passed');
