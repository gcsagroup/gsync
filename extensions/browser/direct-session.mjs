// macOS 完整扩展的 WebDAV 会话。填充票据、书签映射和服务凭据只存在于当前解锁实例。
import {RemoteVault} from './remote-vault.mjs';
import {BookmarkSync} from './bookmarks.mjs';
import {bookmarkCheckpoint,remoteBookmarks} from './remote-bookmarks.mjs';
import {originOf} from './policy.mjs';

export class DirectSession {
  constructor(vault,api,profile) {
    this.vault=vault; this.session=crypto.randomUUID();
    this.checkpoint=bookmarkCheckpoint(vault,profile);
    this.books=new BookmarkSync({bookmarks:api.bookmarks,storage:{local:this.checkpoint.memory}},request=>remoteBookmarks(vault,request));
  }
  static async open(access,api,profile) { return new DirectSession(await RemoteVault.open(access),api,profile); }
  close() { this.permit=null; this.vault.close(); }
  async bookmarks(op,value) {
    await this.checkpoint.load();
    if(op==='preview') return this.books.preview();
    if(op==='removed') return this.books.recordRemoval(value.id,value.info);
    const result=await this.books.sync({firstConfirmed:value===true});
    if(!result?.busy) await this.checkpoint.save();
    return result;
  }
  // 先锁定网页和条目修订，再向仍持有有效一次性票据的顶层页面提供密码。
  async credential(q) {
    const v=this.vault, list=()=>v.requestCredential('credential.list',q);
    if(q.command==='credential.list') return list();
    if(q.command==='credential.prepareFill') {
      if(q.auto) throw new Error('请在扩展中选择要填充的账号');
      await v.refresh();
      const row=await v.record(false,q.itemID);
      if(row.deleted || row.item.kind!=='login' || !originOf(q.url) || originOf(row.item.urls[0])!==originOf(q.url)) throw new Error('账号来源不匹配');
      this.permit={key:crypto.randomUUID(),id:q.itemID,version:row.id,url:q.url,expires:Date.now()+30000};
      return {permit:this.permit.key,origin:originOf(q.url)};
    }
    if(q.command==='credential.redeemFill') {
      const permit=this.permit; this.permit=null;
      if(!permit || permit.key!==q.permit || permit.url!==q.url || permit.expires<Date.now()) throw new Error('填充授权已失效');
      return v.requestCredential('credential.fill',{...q,itemID:permit.id,expected:permit.version});
    }
    if(q.command==='credential.capture') {
      const matches=(await list()).filter(row=>row.username===q.username);
      if(matches.length>1) throw new Error('同名账号需要先在保险库中核对');
      const prior=matches[0] && await v.record(false,matches[0].id);
      return {session:this.session,vaultID:v.id,itemID:prior?.item.id,expected:prior?.id??'new',successURL:''};
    }
    if(q.command==='credential.save' && q.session===this.session && q.vaultID===v.id) {
      const scope=await this.credential({...q,command:'credential.capture'});
      if(scope.expected!==q.expected || scope.itemID!==q.itemID) throw new Error('网站账号已变化，请重新读取表单');
      return v.requestCredential(q.command,q);
    }
    throw new Error('请在扩展中手动确认此操作');
  }
}
