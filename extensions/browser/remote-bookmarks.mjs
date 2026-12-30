// 将浏览器书签操作转换为远端条目修订。书签映射与基线按浏览器配置加密写入远端，会话中的工作数据只驻留内存。
import {canonical, normalizeUUID, validateRemote} from './policy.mjs';
import {ROOTS,isBrowserRoot} from './bookmark-tree.mjs';

// 接入已有书签合并引擎所用的 storage 接口。后台被回收后由远端检查点恢复已提交的映射。
export function memoryStorage() {
  const records=new Map();
  return {
    async get(keys) { return Object.fromEntries([keys].flat().filter(k=>records.has(k)).map(k=>[k,structuredClone(records.get(k))])); },
    async set(items) { for(const [k,v] of Object.entries(items)) records.set(k,structuredClone(v)); },
    async remove(keys) { for(const k of [keys].flat()) records.delete(k); }
  };
}

// 浏览器节点编号不写入本机保险库。一台设备的编号映射和上次确认的书签字段按页保存在远端；
// 解锁后可将离线改名识别为对原书签的编辑，避免按新标题再次导入同一条目。
function snapshot(value) {
  // 协议解码后的键顺序可以不同，比较时仍须包含嵌套字段，例如基线的网址和父目录。
  return JSON.stringify(value, (_key, v) => v && typeof v === 'object' && !Array.isArray(v)
    ? Object.fromEntries(Object.keys(v).sort().map(k => [k, v[k]])) : v);
}
// 一个解锁会话对应一个配置。首次加载全部成功后才能使用映射，保存以清单回执为准。
export function bookmarkCheckpoint(vault,profile) {
  if(!profile || normalizeUUID(profile)!==profile) throw new Error('浏览器配置身份无效');
  const memory=memoryStorage(), hashes=new Map(), known=new Map();
  const context='browser/'+profile+'/';
  let loading;
  function pageOf(key) {
    let h=2166136261;
    for (const c of key) h=Math.imul(h ^ c.charCodeAt(0),16777619);
    return (h>>>24).toString(16).padStart(2,'0');
  }
  async function loadPages() {
    await vault.refresh();
    const pages=vault.root.clients?.[profile], mapping=Object.create(null), baseline=Object.create(null);
    const entries=Object.entries(pages??{}), encoded=new Map();
    // 每批最多并发读取四个不可变页，避免一次发起全部 256 次请求。
    // 本次结果在局部暂存，任何页失败都不影响下一次读取新清单。
    for(let offset=0;offset<entries.length;offset+=4) {
      const batch=entries.slice(offset,offset+4);
      // 失败时也等待本批结束，避免马上重试时叠加仍在途的下载。
      const results=await Promise.allSettled(batch.map(([slot,hash])=>vault.block(hash,context+slot)));
      for(const [i,result] of results.entries()) {
        if(result.status==='rejected') throw result.reason;
        const value=result.value;
        for(const [key,data] of Object.entries(value)) {
          if(!key.startsWith('m/') && !key.startsWith('b/')) throw new Error('浏览器映射字段无效');
          (key.startsWith('m/')?mapping:baseline)[key.slice(2)]=data;
        }
        encoded.set(batch[i][0],snapshot(value));
      }
    }
    await memory.set({bookmarkMapping:mapping,bookmarkBaseline:baseline,bookmarkConnected:!!pages});
    for(const [slot,hash] of entries) {
      hashes.set(slot,hash);
      known.set(slot,encoded.get(slot));
    }
  }
  return {
    memory,
    // 删除通知和同步共用同一次初始化，失败后允许重试，成功后不覆盖会话中的新修改。
    load() {
      return loading??=loadPages().catch(error=>{
        loading=undefined;
        throw error;
      });
    },
    // 映射键与基线键可能落到不同页，同一配置必须整体比较，其他配置仍可独立提交。
    async save() {
      const {bookmarkMapping,bookmarkBaseline}=await memory.get(['bookmarkMapping','bookmarkBaseline']);
      const fields=new Map();
      for(const [prefix,table] of [['m/',bookmarkMapping],['b/',bookmarkBaseline]]) {
        // 比较和编码均在页内排序，无需再对所有浏览器节点做一次全量排序。
        for(const k of Object.keys(table??{})) {
          const key=prefix+k, slot=pageOf(key);
          if(!fields.has(slot)) fields.set(slot,Object.create(null));
          fields.get(slot)[key]=table[k];
        }
      }
      const changes=[];
      for(const slot of new Set([...fields.keys(),...known.keys()])) {
        const value=fields.get(slot), encoded=value?snapshot(value):undefined;
        if(known.get(slot)!==encoded) changes.push({slot,value,encoded});
      }
      if(!changes.length) return;
      await vault.writable();
      const operation=crypto.randomUUID();
      for(let attempt=0;attempt<4;attempt++) {
        await vault.refresh();
        if(!vault.tag) throw new Error('服务缺少强 ETag，无法保存浏览器身份映射');
        const base=vault.root;
        const current=Object.entries(base.clients?.[profile]??{});
        if(current.length!==hashes.size || current.some(([slot,hash])=>hashes.get(slot)!==hash)) {
          throw new Error('本浏览器配置的书签映射已变化，请重新解锁');
        }
        const next=structuredClone(base);
        next.clients??={}; next.clients[profile]??={};
        for(const change of changes) {
          const {slot,value}=change;
          if(value) {
            // 条件提交冲突后复用已上传的不可变页，重试时重新核对整份配置。
            change.hash??=await vault.put(value,context+slot);
            next.clients[profile][slot]=change.hash;
          } else delete next.clients[profile][slot];
        }
        if(await vault.publishManifest(next,operation,base.generation)) {
          for(const {slot,hash,encoded} of changes) {
            if(hash) { hashes.set(slot,hash); known.set(slot,encoded); }
            else { hashes.delete(slot); known.delete(slot); }
          }
          return;
        }
      }
      throw new Error('远端正在变化，书签映射尚未确认');
    }
  };
}
function projection(rows) {
  const live=new Map(rows.filter(r=>!r.deleted).map(r=>[r.id,r]));
  return {items:Array.from(live.values(),r=>({id:r.id,title:r.title,kind:r.kind,order:r.order,
    parentID:isBrowserRoot(r.id)?null:live.get(r.parent)?.kind==='folder'?r.parent:ROOTS.toolbar,urls:r.url?[r.url]:[]})),
    deleted:rows.filter(r=>r.deleted && !isBrowserRoot(r.id)).map(r=>r.id)};
}
// 根据合并后的结构保护仍有子项的目录。每个待删除身份最多从集合移除一次，环也能终止。
function removableFoldersAndBookmarks(index, deleted) {
  const removed=new Set(deleted.filter(id=>!isBrowserRoot(id)));
  for(const row of index.values()) {
    if(row.deleted || removed.has(row.id)) continue;
    let parent=row.parent;
    while(removed.delete(parent)) parent=index.get(parent)?.parent;
    if(!removed.size) break;
  }
  return removed;
}

// 直连入口只接收书签增量。原有条目按浏览器基线合并，最后一次提交更新和允许的删除。
export async function remoteBookmarks(vault,request) {
  if(request.command==='bookmarks.pull') return projection(await vault.list(true));
  if(request.command!=='bookmarks.apply') throw new Error('未知书签操作');
  validateRemote(request.items,request.deleted);
  const rows=await vault.list(true);
  if(!request.items.length && !request.deleted.length) return projection(rows);
  const index=new Map(rows.map(r=>[r.id,r])), revisions=[];
  for(const update of request.items) {
    const row=index.get(update.id);
    if(row && row.kind!==update.kind) throw new Error('书签类型已变更');
    // 系统根以库中的角色为准，浏览器本地化标题不需要下载正文或生成修订。
    if(isBrowserRoot(update.id) && (row || update.kind!=='folder' || update.parentID)) continue;
    const old=row?await vault.record(true,update.id):null;
    if(old && old.item.kind!==update.kind) throw new Error('书签类型已变更');
    const item=old?structuredClone(old.item):{id:update.id,kind:update.kind,fields:{},notes:'',tags:[],attachments:[],sourceData:{}};
    if(isBrowserRoot(update.id)) item.fields.browserRoot=update.fields?.browserRoot;
    const baseline=request.baselines?.[update.id];
    for(const field of ['title','order','parentID','urls']) {
      if(!old || !baseline || JSON.stringify(baseline[field])!==JSON.stringify(update[field])) {
        if(field==='parentID' && !update.parentID) delete item.parentID;
        else item[field]=update[field];
      }
    }
    if(!old || old.deleted || canonical(item)!==canonical(old.item)) {
      revisions.push(vault.revise(item,old,false));
      // 更新私有索引，不能提前修改保险库缓存。新建、恢复和移动都会改变删除保护范围。
      index.set(item.id,{id:item.id,parent:item.parentID,deleted:false});
    }
  }
  for(const id of removableFoldersAndBookmarks(index,request.deleted)) {
    if(!index.has(id) || index.get(id).deleted) continue;
    const prior=await vault.record(true,id);
    revisions.push(vault.revise(prior.item,prior,true));
  }
  await vault.commit(true,revisions);
  return projection(revisions.length?await vault.list(true):rows);
}
