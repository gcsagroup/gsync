// 在与打包扩展相同的模块上验证导航竞态与自动填充来源限制，全程使用合成表单。
import assert from 'node:assert/strict';
import {pathToFileURL} from 'node:url';
import {join} from 'node:path';
const {manualCredential}=await import(pathToFileURL(join(process.argv[2],'credentials.mjs')).href);

const current = {id:9,url:'https://example.test/login'};
let tab=current, calls=[];
const api={tabs:{async query(){return [tab];}},scripting:{async executeScript(spec){
  assert.deepEqual(spec.target,{tabId:9,frameIds:[0]});
  calls.push(spec.args[0]);
  return [{result:spec.args[0]==='capture'?{username:'fixture',password:'fixture-only'}:true}];
}}};
const selected={action:'fill',automatic:true,tabId:9,origin:'https://example.test',itemID:'fixture-account'};
await manualCredential(api,selected,async request=>{
  assert.equal(request.automatic,true); assert.equal(request.url,current.url);
  return {username:'fixture',password:'fixture-only'};
});
assert.deepEqual(calls,['mark','fill']);
calls=[];
await assert.rejects(manualCredential(api,{...selected,origin:'https://other.test'},()=>{throw Error('意外读取凭据');}));
assert.deepEqual(calls,[]);
await assert.rejects(manualCredential(api,selected,async()=>{
  tab={...current,url:'https://other.test/login'};
  return {username:'fixture',password:'fixture-only'};
}));
assert.deepEqual(calls,['mark']);
tab=current; calls=[];
await manualCredential(api,{action:'saveCredential'},async request=>{
  assert.equal(request.command,'credential.save'); assert.equal(request.url,current.url);
  assert.equal(request.password,'fixture-only');
});
assert.deepEqual(calls,['mark','capture']);
console.log('Manual credential flow, navigation guard and automatic origin scope passed');
