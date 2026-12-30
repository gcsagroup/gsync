// 模拟浏览器存储与原生宿主，验证回退、写入确认和失败重试，不调用真实浏览器。
import test from 'node:test';
import assert from 'node:assert/strict';
import {NativeWrites} from '../extensions/browser/native-writes.mjs';

const original = {id:'8',title:'原有',url:'https://example.invalid/old',parentId:'1'};
const item = {id:'用于测试的书签身份',kind:'bookmark',title:'新增',urls:['https://example.invalid/new']};
function fixture(outcome) {
  const nodes=[{...original}], store={}, calls=[];
  const api={
    storage:{local:{async get(key){return {[key]:store[key]};},async set(obj){Object.assign(store,structuredClone(obj));},async remove(key){delete store[key];}}},
    bookmarks:{async getChildren(){return structuredClone(nodes);}},
    runtime:{async sendNativeMessage(_,message){
      calls.push(message);
      if (message.nativeBookmarkRoute!=='write') return {outcome:'available'};
      return {outcome:await outcome(nodes,message.request)};
    }}
  };
  return {writer:new NativeWrites(api),nodes,store,calls};
}
test('空目录、文件夹和末尾插入直接交给扩展',async()=>{
  const f=fixture(()=>assert.fail());
  assert.equal(await f.writer.create('1',0,item,[]),null);
  assert.equal(await f.writer.create('1',1,item,f.nodes),null);
  assert.equal(await f.writer.create('1',0,item,[{id:'9',title:'目录'}]),null);
  assert.equal(f.calls.length,0);
});
test('超限目录和消息不写恢复标记，并行探测只请求一次授权',async()=>{
  const f=fixture(()=>assert.fail());
  const storage=f.writer.api.storage.local;
  const save=storage.set;
  storage.set=async values=>{
    assert.ok(!Object.hasOwn(values,'pendingNativeCreate'),'未发送的请求不能进入恢复流程');
    await save(values);
  };
  assert.equal(await f.writer.create('1',0,item,Array(3001).fill(original)),null);
  assert.equal(await f.writer.create('1',-1,item,f.nodes),null);
  assert.equal(f.calls.length,0);
  assert.deepEqual(await Promise.all([f.writer.supports(),f.writer.supports()]),[true,true]);
  assert.equal(await f.writer.create('1',0,{...item,title:'中'.repeat(300000)},f.nodes),null);
  assert.deepEqual(f.calls.map(x=>x.nativeBookmarkRoute),['available','authorize']);
});

// 丢失回执后，其他同步已认领的身份不能覆盖，清理中断也不应重复保存整份映射。
test('原生恢复保留冲突映射和待核对记录，同一身份重试只清理标记',async()=>{
  const f=fixture(()=>{throw Error('中断');});
  await assert.rejects(f.writer.create('1',0,item,f.nodes),/中断/);
  f.nodes.push({id:'11',title:item.title,url:item.urls[0]});
  f.store.bookmarkMapping={'11':'other'};
  f.writer.api.storage.local.set=async()=>assert.fail('不应覆盖已保存的映射');
  await assert.rejects(f.writer.recoverCreate(),/身份已变化/);
  assert.equal(f.store.bookmarkMapping['11'],'other');
  assert.equal(f.store.pendingNativeCreate.uuid,item.id);
  f.store.bookmarkMapping['11']=item.id;
  assert.equal((await f.writer.recoverCreate()).id,'11');
  assert.equal(f.store.pendingNativeCreate,undefined);
});
test('原生新增回读浏览器身份；未发送写入时才返回备用通道',async()=>{
  const f=fixture(nodes=>{nodes.unshift({id:'9',title:item.title,url:item.urls[0]});return 'sent';});
  assert.equal((await f.writer.create('1',0,item,f.nodes)).id,'9');
  assert.equal(f.store.bookmarkMapping['9'],item.id);
  const unavailable=fixture(()=>'fallback');
  assert.equal(await unavailable.writer.create('1',0,item,unavailable.nodes),null);
  assert.equal(unavailable.store.pendingNativeCreate,undefined);
});
test('原生新增丢失回执后先恢复映射，绝不再次创建',async()=>{
  const f=fixture(()=>{throw Error('回执丢失');});
  await assert.rejects(f.writer.create('1',0,item,f.nodes));
  await assert.rejects(f.writer.recoverCreate(),/暂停重复写入/);
  f.nodes.push({id:'10',title:item.title,url:item.urls[0]});
  assert.equal((await f.writer.recoverCreate()).id,'10');
  assert.equal(f.calls.filter(x=>x.nativeBookmarkRoute==='write').length,1);
});
test('原生改名从同一浏览器节点回读，删除直接交给浏览器 API',async()=>{
  const f=fixture((nodes,request)=>{if(request.operation==='rename')nodes[0].title=request.title;else nodes.splice(0,1);return 'sent';});
  assert.equal(await f.writer.existing('rename',{...original},{title:'已改',urls:[original.url]}),true);
  const calls=f.calls.length;
  assert.equal(await f.writer.existing('delete',{...f.nodes[0]},{}),false);
  assert.equal(f.calls.length,calls,'删除不得进入可能等待的原生宿主');
  assert.equal(f.nodes.length,1,'原生路由没有发送删除');
});
