// 只替换本地合并和远端检查点，按确定的回执顺序验证解锁会话的生命周期。
import test from 'node:test';
import assert from 'node:assert/strict';
import {DirectSession} from '../extensions/browser/direct-session.mjs';

function fixture() {
  const calls=[];
  const session=new DirectSession({close:()=>calls.push('closed')},{bookmarks:{}},crypto.randomUUID());
  session.checkpoint={async load(){},async save(){calls.push('save');}};
  session.books={
    async sync({firstConfirmed}) {calls.push(firstConfirmed); return {message:'完成'};},
    async preview() {return {localCount:2};},
    async recordRemoval(id) {calls.push(id);}
  };
  return {session,calls};
}

// 保存阶段仍然独占映射，但浏览器的删除通知不能遗漏。
test('检查点提交期间拒绝重复合并并接收删除事件',async()=>{
  const {session,calls}=fixture();
  const started=Promise.withResolvers(), release=Promise.withResolvers();
  session.checkpoint.save=()=>{started.resolve(); return release.promise;};
  const first=session.bookmarks('sync',true);
  await started.promise;
  assert.deepEqual(await session.bookmarks('sync'),{busy:true});
  await assert.rejects(session.bookmarks('preview'),/正在执行/);
  await session.bookmarks('removed',{id:'row'});
  release.resolve();
  assert.deepEqual(await first,{message:'完成'});
  assert.deepEqual(calls,[true,'row']);
});

// 非法操作和预览不写入；提交失败后下一次同步必须能继续。
test('只允许显式同步保存，失败后释放占用',async()=>{
  const {session,calls}=fixture();
  await assert.rejects(session.bookmarks('other'),/未知/);
  assert.deepEqual(await session.bookmarks('preview'),{localCount:2});
  const save=session.checkpoint.save;
  session.checkpoint.save=async()=>{throw new Error('写入失败');};
  await assert.rejects(session.bookmarks('sync'),/写入失败/);
  session.checkpoint.save=save;
  await session.bookmarks('sync');
  assert.deepEqual(calls,[false,false,'save']);
});

// 锁定不会撤回已经发出的请求，但后续阶段不得继续写入或向界面报告成功。
test('加载、合并和保存时锁定都使在途结果失效',async()=>{
  for(const step of ['load','sync','save']) {
    const {session,calls}=fixture();
    const target=step==='sync'?session.books:session.checkpoint;
    target[step]=async()=>session.close();
    await assert.rejects(session.bookmarks('sync'),/已锁定/);
    session.close();
    await assert.rejects(session.bookmarks('preview'),/已锁定/);
    await assert.rejects(session.credential({command:'credential.list'}),/已锁定/);
    assert.deepEqual(calls,step==='save'?[false,'closed']:['closed']);
  }
});
