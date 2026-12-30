// 目录和站点共用排序索引。每个组有自己的加密叶页，翻页只请求游标之后需要显示的部分。
import {originOf} from './policy.mjs';
const encoder=new TextEncoder();
async function groupId(scope) {
  const hash=new Uint8Array(await crypto.subtle.digest('SHA-256',encoder.encode(scope)));
  return Array.from(hash,b=>b.toString(16).padStart(2,'0')).join('');
}
function key(order,id) {
  return (BigInt(order)+(1n<<63n)).toString(16).padStart(16,'0')+id;
}
function scopes(books,row) {
  if(!row || row.deleted) return [];
  if(books) return row.kind==='folder'?['d/'+row.parent,'folders']:['d/'+row.parent];
  const origin=originOf(row.url);
  return row.kind==='login' && origin?['s/'+origin]:[];
}
function project(row) {
  return Object.fromEntries(['id','kind','title','url','username','parent','order'].map(k=>[k,row[k]]));
}
// 写入只需找到当前键所属的页，避免每改一行都把全部边界重新排序。
function lower(bounds,k) {
  let best='';
  for(const bound of Object.keys(bounds)) if(bound<=k && bound>best) best=bound;
  return best;
}

// 目录、暂存叶页与待发布集合只在同一个清单事务中共享。
export class RemoteLookup {
  // roots 是当前事务的清单分片表。只有调用 flush 后才可发布该清单。
  constructor(vault,roots) {
    this.vault=vault; this.roots=roots;
    this.shards=new Map(); this.groups=new Map(); this.changed=new Set();
  }
  async group(scope) {
    if(this.groups.has(scope)) return this.groups.get(scope);
    const id=await groupId(scope), prefix=id.slice(0,2);
    if(!this.shards.has(prefix)) {
      this.shards.set(prefix,this.roots[prefix]?await this.vault.block(this.roots[prefix],'lookup/'+prefix):{});
    }
    const part=this.shards.get(prefix);
    if(!this.groups.has(scope)) {
      this.groups.set(scope,{id,part,bounds:part[id]?await this.vault.block(part[id],'group/'+id):{},dirty:new Map()});
    }
    return this.groups.get(scope);
  }
  // 新分裂的页尚无远端引用，已修改的页也不能再读旧版本。
  async leaf(g,bound) {
    return g.dirty.get(bound) ?? this.vault.block(g.bounds[bound],'rows/'+g.id);
  }
  // 游标指向最后一条已显示记录。零条请求不触发分片读取，Infinity 用于列出全部结果。
  async query(scope,after,limit) {
    if(!(limit>0)) return [];
    const g=await this.group(scope), k=after?key(after.order,after.id):'', rows=[];
    const starts=Object.keys(g.bounds).sort();
    const first=starts.findLastIndex(start=>start<=k);
    for(let i=Math.max(0,first);i<starts.length;++i) {
      const leaf=await this.leaf(g,starts[i]);
      for(const pos of Object.keys(leaf).sort()) {
        if(pos>k) rows.push(leaf[pos]);
        if(rows.length===limit) return rows;
      }
    }
    return rows;
  }
  async change(scope,row,remove) {
    const g=await this.group(scope), k=key(row.order,row.id), bound=lower(g.bounds,k);
    if(!Object.hasOwn(g.bounds,bound)) {
      if(remove) return;
      g.bounds[bound]=''; g.dirty.set(bound,{});
    }
    const leaf=await this.leaf(g,bound);
    if(remove && !Object.hasOwn(leaf,k)) return;
    this.changed.add(g);
    g.dirty.set(bound,leaf);
    if(remove) {
      delete leaf[k];
      if(!Object.keys(leaf).length) { delete g.bounds[bound]; g.dirty.delete(bound); }
    } else {
      leaf[k]=row;
      const keys=Object.keys(leaf);
      if(keys.length>48) {
        keys.sort();
        const right={};
        for(const pos of keys.slice(24)) { right[pos]=leaf[pos]; delete leaf[pos]; }
        g.bounds[keys[24]]=''; g.dirty.set(keys[24],right);
      }
    }
  }
  async replace(books,old,row) {
    const before=old && project(old), after=project(row);
    if(old && old.deleted===row.deleted && Object.keys(after).every(k=>before[k]===after[k])) return;
    for(const scope of scopes(books,old)) await this.change(scope,before,true);
    for(const scope of scopes(books,row)) await this.change(scope,after,false);
  }
  // 删除最后一行也要发布空目录的移除。所有写入成功后才清除暂存状态，失败可重试。
  async flush() {
    const prefixes=new Set();
    for(const g of this.changed) {
      prefixes.add(g.id.slice(0,2));
      for(const [bound,leaf] of g.dirty) g.bounds[bound]=await this.vault.put(leaf,'rows/'+g.id);
      if(Object.keys(g.bounds).length) g.part[g.id]=await this.vault.put(g.bounds,'group/'+g.id);
      else delete g.part[g.id];
    }
    for(const prefix of prefixes) {
      const part=this.shards.get(prefix);
      if(Object.keys(part).length) this.roots[prefix]=await this.vault.put(part,'lookup/'+prefix);
      else delete this.roots[prefix];
    }
    for(const g of this.changed) g.dirty.clear();
    this.changed.clear();
  }
}
