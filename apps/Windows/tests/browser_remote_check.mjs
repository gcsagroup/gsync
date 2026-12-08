// 对真实 Windows 服务和客户端创建的保险库进行跨语言读写，覆盖来源隔离、更新、历史和二进制边界。
import assert from 'node:assert/strict';
import {RemoteVault} from '../../../extensions/browser/remote-vault.mjs';
import {encodeValue,decodeValue} from '../../../extensions/browser/vault-wire.mjs';
import {bookmarkCheckpoint,remoteBookmarks} from '../../../extensions/browser/remote-bookmarks.mjs';

const scalar=[-9223372036854775808n,18446744073709551615n,'中文',false,null,new Uint8Array([0,255])];
assert.deepEqual(decodeValue(encodeValue(scalar)),scalar);
assert.throws(()=>decodeValue(Uint8Array.of(24,...Array(10).fill(255))));
assert.throws(()=>decodeValue(Uint8Array.of(50,255)));
const vault=await RemoteVault.open({address:process.argv[2],user:'fixture',password:'fixture-only',master:'fixture-master'});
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
