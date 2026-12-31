// macOS 完整扩展的 WebDAV 会话。填充票据、书签映射和服务凭据只存在于当前解锁实例。
import {RemoteVault} from './remote-vault.mjs';
import {BookmarkSync} from './bookmarks.mjs';
import {bookmarkCheckpoint,remoteBookmarks} from './remote-bookmarks.mjs';
import {originOf} from './policy.mjs';

// 每次解锁独占一套映射。关闭后不再发起新的读写，也不接受迟到的同步回执。
export class DirectSession {
  closed=false;
  bookmarkActive=false;

  constructor(vault,api,profile) {
    this.vault=vault; this.session=crypto.randomUUID();
    this.checkpoint=bookmarkCheckpoint(vault,profile);
    this.books=new BookmarkSync({bookmarks:api.bookmarks,storage:{local:this.checkpoint.memory}},request=>remoteBookmarks(vault,request));
  }
  // 成功打开远端保险库后才构建对应配置的检查点。
  static async open(access,api,profile) { return new DirectSession(await RemoteVault.open(access),api,profile); }
  // 重复锁定只释放一次底层会话。
  close() {
    if(this.closed) return;
    this.closed=true;
    this.permit=null;
    this.vault.close();
  }
  ensureOpen() {
    if(this.closed) throw new Error('保险库已锁定');
  }
  // 合并引擎只保护本地处理阶段，直连还需等远端清单确认，避免新一轮覆盖待提交的映射。
  async bookmarks(op,value) {
    this.ensureOpen();
    if(op==='removed') {
      // 浏览器可能在合并期间发出删除事件，标记独立存储，不能被忙状态吞掉。
      await this.checkpoint.load();
      this.ensureOpen();
      return this.books.recordRemoval(value.id,value.info);
    }
    if(op!=='preview' && op!=='sync') throw new Error('未知书签操作');
    if(this.bookmarkActive) {
      if(op==='preview') throw new Error('书签任务正在执行，请稍后预览');
      return {busy:true};
    }
    this.bookmarkActive=true;
    try {
      await this.checkpoint.load();
      this.ensureOpen();
      const result=op==='preview' ? await this.books.preview() : await this.books.sync({firstConfirmed:value===true});
      this.ensureOpen();
      if(op==='sync' && !result?.busy) {
        await this.checkpoint.save();
        this.ensureOpen();
      }
      return result;
    } finally {
      this.bookmarkActive=false;
    }
  }
  // 先锁定网页和条目修订，再向仍持有有效一次性票据的顶层页面提供密码。
  async credential(q) {
    this.ensureOpen();
    const v=this.vault, list=()=>v.requestCredential('credential.list',q);
    if(q.command==='credential.list') return list();
    if(q.command==='credential.prepareFill') {
      if(q.auto) throw new Error('请在扩展中选择要填充的账号');
      await v.refresh();
      const row=await v.record(false,q.itemID);
      this.ensureOpen();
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
